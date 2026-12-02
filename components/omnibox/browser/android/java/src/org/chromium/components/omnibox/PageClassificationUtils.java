// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.omnibox;

import org.chromium.build.annotations.NullMarked;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;

/** Utility methods for checking page classifications. */
@NullMarked
public class PageClassificationUtils {
    private PageClassificationUtils() {}

    /**
     * Returns whether the given page classification represents Hub Search or Tab Search Overlay.
     *
     * @param pageClassification The page classification to check.
     */
    public static boolean isHubOrTabSearch(@PageClassification int pageClassification) {
        return pageClassification == PageClassification.ANDROID_HUB
                || pageClassification == PageClassification.ANDROID_TAB_SEARCH_OVERLAY;
    }

    /**
     * Returns whether Fusebox and AI Mode support {@code pageClassification}.
     *
     * @param pageClassification The raw page classification to check.
     * @param isOneStepAimAccessEnabled Whether the one-step AIM access feature is enabled.
     * @return Whether Fusebox and AI Mode support {@code pageClassification}.
     */
    public static boolean isFuseboxSupportedPageClassification(
            @PageClassification int pageClassification, boolean isOneStepAimAccessEnabled) {
        return switch (pageClassification) {
            // LINT.IfChange(FuseboxSupportedPageClassifications)
            case PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS,
                    PageClassification.SEARCH_RESULT_PAGE_NO_SEARCH_TERM_REPLACEMENT,
                    PageClassification.BLANK,
                    PageClassification.HOME_PAGE,
                    PageClassification.OTHER ->
                    true;
            case PageClassification.ANDROID_SEARCH_WIDGET,
                    PageClassification.ANDROID_SHORTCUTS_WIDGET ->
                    isOneStepAimAccessEnabled;
            // LINT.ThenChange(//components/omnibox/browser/android/java/src/org/chromium/components/omnibox/AutocompleteInput.java:FuseboxSupportedPageClassifications)
            default -> false;
        };
    }
}
