// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.bottombar;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.ui.actions.ActionId;
import org.chromium.chrome.browser.ui.bottombar.BottomBarMetrics.GlicIneligibilityReason;

/** Helper class to resolve the eligibility of bottom bar actions based on profile. */
@NullMarked
public class BottomBarActionEligibility {

    /** Represents a sentinel value indicating that no action is eligible. */
    public static final @ActionId int ACTION_NONE = ActionId.NONE;

    /**
     * Returns whether the GLIC bottom bar setting toggle should be shown for the given profile.
     *
     * <p>The toggle is shown if GLIC is enabled for the profile (even if the user has not completed
     * FRE), or if enterprise policy disables GLIC for a profile that should still show GLIC
     * settings so the toggle can be shown in its disabled state. Otherwise, returns false.
     *
     * @param profile The current user profile.
     * @return True if the setting toggle should be shown.
     */
    public static boolean shouldShowBottomBarGlicSetting(@Nullable Profile profile) {
        if (profile == null || !BottomBarConfigUtils.isGlicSettingToggleParamEnabled()) {
            return false;
        }
        Profile originalProfile = profile.getOriginalProfile();
        if (GlicEnabling.isEnabledForProfile(originalProfile)) {
            return true;
        }
        return GlicEnabling.isDisabledByPolicy(originalProfile)
                && GlicEnabling.shouldShowSettingsPage(originalProfile);
    }

    /**
     * Resolves the static candidate action (if any) for the bottom bar's shared extra container for
     * the given profile, ignoring the user's Settings toggle.
     *
     * @param profile The current user profile.
     * @return The candidate {@link ActionId} ({@link ActionId#GLIC}), or {@link #ACTION_NONE} if no
     *     action is eligible.
     */
    @ActionId
    static int resolveCandidateExtraAction(@Nullable Profile profile) {
        if (profile == null) {
            return ACTION_NONE;
        }
        return GlicEnabling.isEnabledForProfile(profile.getOriginalProfile())
                ? ActionId.GLIC
                : ACTION_NONE;
    }

    /**
     * Resolves the extra action (if any) that can be displayed in the bottom bar's shared extra
     * container for the given profile.
     *
     * <p>This is a pure resolver and does not record eligibility metrics; callers that need to emit
     * startup ineligibility metrics should call {@link
     * #recordGlicIneligibilityReasonIfNeeded(Profile)}.
     *
     * @param profile The current user profile.
     * @return The candidate {@link ActionId} ({@link ActionId#GLIC}), or {@link #ACTION_NONE} if no
     *     action is eligible.
     */
    @ActionId
    public static int getCandidateExtraAction(@Nullable Profile profile) {
        if (profile == null) {
            return ACTION_NONE;
        }

        Profile originalProfile = profile.getOriginalProfile();
        return GlicEnabling.isEnabledForProfile(originalProfile)
                        && BottomBarConfigUtils.isGlicButtonEnabled(originalProfile)
                ? ActionId.GLIC
                : ACTION_NONE;
    }

    /**
     * Records the reason why GLIC is ineligible to be shown in the bottom bar for the given
     * profile, if GLIC is not currently eligible.
     *
     * @param profile The current user profile.
     */
    public static void recordGlicIneligibilityReasonIfNeeded(@Nullable Profile profile) {
        if (profile == null) {
            return;
        }

        Profile originalProfile = profile.getOriginalProfile();
        if (!GlicEnabling.isEnabledForProfile(originalProfile)) {
            BottomBarMetrics.recordGlicIneligibilityReason(
                    GlicIneligibilityReason.PROFILE_INELIGIBLE);
            return;
        }

        if (!BottomBarConfigUtils.isGlicButtonEnabled(originalProfile)) {
            BottomBarMetrics.recordGlicIneligibilityReason(
                    GlicIneligibilityReason.USER_DISABLED_IN_SETTINGS);
        }
    }
}
