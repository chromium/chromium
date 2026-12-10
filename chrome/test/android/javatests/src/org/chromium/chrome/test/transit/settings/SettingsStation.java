// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.settings;

import org.chromium.base.test.transit.Station;
import org.chromium.chrome.browser.ChromeBaseAppCompatActivity;
import org.chromium.chrome.browser.settings.SettingsActivity;
import org.chromium.chrome.browser.settings.SettingsInTab;

/**
 * The Activity hosting a Settings screen.
 *
 * <p>The Settings contents are modeled by a {@link SettingsFacility}; prefer {@link
 * SettingsFacility#showing(Class)} to enter both together.
 */
public class SettingsStation extends Station<ChromeBaseAppCompatActivity> {
    @SuppressWarnings("unchecked")
    public SettingsStation() {
        super(
                (Class<ChromeBaseAppCompatActivity>)
                        (SettingsInTab.shouldOpenSettingsInTab()
                                ? ChromeBaseAppCompatActivity.class
                                : SettingsActivity.class));
        if (SettingsInTab.shouldOpenSettingsInTab()) {
            // TODO(crbug.com/521895796): Model Settings in a tab as a page Station.
            mActivityElement.allowSubclasses();
        }
    }
}
