// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.safe_browsing.settings;

import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.settings.search.ChromeBaseSearchIndexProvider;

/** Fragment containing standard protection settings. */
@NullMarked
public class StandardProtectionSettingsFragment extends SafeBrowsingSettingsFragmentBase {
    @VisibleForTesting static final String PREF_SUBTITLE = "subtitle";

    @Override
    protected int getPreferenceResource() {
        return R.xml.standard_protection_preferences;
    }

    @Override
    public @AnimationType int getAnimationType() {
        return AnimationType.PROPERTY;
    }

    public static final ChromeBaseSearchIndexProvider SEARCH_INDEX_DATA_PROVIDER =
            new ChromeBaseSearchIndexProvider(
                    StandardProtectionSettingsFragment.class.getName(),
                    ChromeBaseSearchIndexProvider.INDEX_OPT_OUT);
}
