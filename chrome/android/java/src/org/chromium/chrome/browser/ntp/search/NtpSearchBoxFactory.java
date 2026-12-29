// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp.search;

import android.content.Context;
import android.view.ViewStub;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.ntp.NewTabPageManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.omnibox.OmniboxFeaturesClass;
import org.chromium.ui.base.WindowAndroid;

/** Factory for creating {@link NtpSearchBox} instances. */
@NullMarked
public class NtpSearchBoxFactory {
    public static NtpSearchBox createSearchBox(
            Context context,
            ViewStub viewStub,
            boolean isLff,
            ActivityLifecycleDispatcher activityLifecycleDispatcher,
            boolean isIncognito,
            WindowAndroid windowAndroid,
            NewTabPageManager newTabPageManager,
            Profile profile,
            BackPressManager backPressManager) {
        // TODO(https://crbug.com/507131334): || with OmniboxCapabilities.isDesktopPlatform() when
        // more functional.
        if (OmniboxFeaturesClass.ForceAndroidRealbox.isEnabled()) {
            return new RealboxCoordinator(viewStub, backPressManager);
        } else {
            return new SearchBoxCoordinator(
                    context,
                    viewStub,
                    isLff,
                    activityLifecycleDispatcher,
                    isIncognito,
                    windowAndroid,
                    newTabPageManager,
                    profile);
        }
    }
}
