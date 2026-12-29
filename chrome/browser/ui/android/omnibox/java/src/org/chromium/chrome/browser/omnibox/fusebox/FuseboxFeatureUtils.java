// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.fusebox;

import android.content.Context;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.components.omnibox.OmniboxFeaturesClass;
import org.chromium.components.search_engines.TemplateUrlService;

/** Helper class for checking Fusebox-related features. */
@NullMarked
public class FuseboxFeatureUtils {

    private FuseboxFeatureUtils() {}

    /**
     * Returns whether the New Tab Page "plus" button should be displayed.
     *
     * @param context The current context.
     * @param profile The active profile.
     * @param templateUrlService The template URL service.
     * @return Whether the NTP plus button should be displayed.
     */
    public static boolean shouldShowNtpPlusButton(
            Context context,
            @Nullable Profile profile,
            @Nullable TemplateUrlService templateUrlService) {
        return profile != null
                && !profile.isOffTheRecord()
                && OmniboxFeatures.isMultimodalInputEnabled(context)
                && OmniboxFeaturesClass.ShowNtpPlusButton.getValue()
                && OmniboxCapabilities.isFuseboxSupportedDeviceType()
                && ComposeboxQueryControllerBridge.isFuseboxEligibleForProfile(profile)
                && templateUrlService != null
                && templateUrlService.isDefaultSearchEngineGoogle();
    }

    /**
     * Returns whether the Fusebox guided tour can be offered on the current device and profile.
     *
     * @param context The current context.
     * @param profile The active profile.
     * @return Whether the Fusebox guided tour is currently eligible.
     */
    public static boolean isFuseboxGuidedTourEligible(Context context, @Nullable Profile profile) {
        return OmniboxFeatures.sFuseboxUserEdGuidedTour.isEnabled()
                && !OmniboxCapabilities.isDesktopPlatform()
                && profile != null
                && !profile.isOffTheRecord()
                && OmniboxFeatures.isMultimodalInputEnabled(context)
                && ComposeboxQueryControllerBridge.isFuseboxEligibleForProfile(profile);
    }
}
