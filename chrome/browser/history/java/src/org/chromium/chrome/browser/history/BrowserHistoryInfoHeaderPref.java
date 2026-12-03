// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.components.prefs.PrefService;

@NullMarked
class BrowserHistoryInfoHeaderPref implements InfoHeaderPref {
    private final PrefService mPrefService;

    /**
     * @param prefService The prefs of the profile that stores the header state.
     */
    BrowserHistoryInfoHeaderPref(PrefService prefService) {
        mPrefService = prefService;
    }

    @Override
    public boolean isVisible() {
        return mPrefService.getBoolean(Pref.HISTORY_HOME_SHOW_INFO);
    }

    @Override
    public void setVisible(boolean show) {
        mPrefService.setBoolean(Pref.HISTORY_HOME_SHOW_INFO, show);
    }
}
