// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.settings;

import org.chromium.base.test.transit.Station;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.ChromeBaseAppCompatActivity;
import org.chromium.chrome.browser.settings.SettingsActivity;
import org.chromium.chrome.browser.settings.SettingsInTab;
import org.chromium.chrome.browser.settings.SettingsInTabTestActivity;

/**
 * The standalone Activity hosting a Settings screen ({@link SettingsActivity} or {@link
 * SettingsInTabTestActivity}).
 *
 * <p>When Settings opens in a tab, it is hosted by {@link SettingsPageStation} instead. The
 * Settings contents are modeled by a {@link SettingsFacility}; prefer {@link
 * SettingsFacility#showing(Class)} to open browser-initiated Settings.
 */
@NullMarked
public class SettingsStation extends Station<ChromeBaseAppCompatActivity> {
    public SettingsStation() {
        this(getDefaultActivityClass());
    }

    @SuppressWarnings("unchecked")
    SettingsStation(Class<? extends ChromeBaseAppCompatActivity> activityClass) {
        super((Class<ChromeBaseAppCompatActivity>) activityClass);
    }

    private static Class<? extends ChromeBaseAppCompatActivity> getDefaultActivityClass() {
        return SettingsInTab.shouldOpenSettingsInTab()
                ? SettingsInTabTestActivity.class
                : SettingsActivity.class;
    }
}
