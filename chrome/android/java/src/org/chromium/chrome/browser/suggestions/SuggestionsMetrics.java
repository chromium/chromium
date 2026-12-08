// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.suggestions;

import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/** Exposes methods to report suggestions related events, for UMA or Fetch scheduling purposes. */
@NullMarked
public abstract class SuggestionsMetrics {
    private SuggestionsMetrics() {}

    // UI Element interactions

    /**
     * Records that the suggestions surface is visible.
     *
     * @param profile The profile of the surface. Incognito uses its original profile.
     */
    public static void recordSurfaceVisible(Profile profile) {
        PrefService prefs = UserPrefs.get(profile.getOriginalProfile());
        if (!prefs.getBoolean(Pref.CONTENT_SUGGESTIONS_SHOWN)) {
            RecordUserAction.record("Suggestions.FirstTimeSurfaceVisible");
            prefs.setBoolean(Pref.CONTENT_SUGGESTIONS_SHOWN, true);
        }

        RecordUserAction.record("Suggestions.SurfaceVisible");
    }

    public static void recordSurfaceHidden() {
        RecordUserAction.record("Suggestions.SurfaceHidden");
    }

    public static void recordTileTapped() {
        RecordUserAction.record("Suggestions.Tile.Tapped");
    }

    public static void recordExpandableHeaderTapped(boolean expanded) {
        if (expanded) {
            RecordUserAction.record("Suggestions.ExpandableHeader.Expanded");
        } else {
            RecordUserAction.record("Suggestions.ExpandableHeader.Collapsed");
        }
    }
}
