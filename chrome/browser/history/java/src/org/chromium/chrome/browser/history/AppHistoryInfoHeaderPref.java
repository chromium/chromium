// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.components.prefs.PrefService;

/**
 * {@link InfoHeaderPref} for app-specific history. History UI starts with the text visible only for
 * the first time user opens the history page. From the next time, the UI opens with the info text
 * hidden, visible by the info toggle button.
 */
@NullMarked
class AppHistoryInfoHeaderPref implements InfoHeaderPref {
    private final PrefService mPrefService;

    /**
     * @param prefService The prefs of the profile that stores the header state.
     */
    AppHistoryInfoHeaderPref(PrefService prefService) {
        mPrefService = prefService;
    }

    @Override
    public boolean isVisible() {
        boolean infoSeen = mPrefService.getBoolean(Pref.HISTORY_APP_SPECIFIC_INFO_SEEN);
        if (!infoSeen) {
            mPrefService.setBoolean(Pref.HISTORY_APP_SPECIFIC_INFO_SEEN, true);
        }
        return !infoSeen; // Should show the text if not already seen by users.
    }
}
