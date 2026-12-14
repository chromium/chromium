// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.device_dialog;

import org.chromium.build.annotations.NullMarked;
import org.chromium.components.location.LocationUtils;

/** Fake {@link LocationUtils} with configurable permission and system setting flags. */
@NullMarked
class FakeLocationUtils extends LocationUtils {
    public boolean mLocationGranted;
    public boolean mSystemLocationSettingsEnabled = true;

    @Override
    public boolean hasAndroidLocationPermission() {
        return mLocationGranted;
    }

    @Override
    public boolean isSystemLocationSettingEnabled() {
        return mSystemLocationSettingsEnabled;
    }
}
