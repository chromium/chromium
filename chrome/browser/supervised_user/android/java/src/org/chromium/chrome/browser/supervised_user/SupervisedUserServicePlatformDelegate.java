// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.supervised_user;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHostUtils;

@NullMarked
class SupervisedUserServicePlatformDelegate {
    /** Closes all open incognito tabs for the given {@link Profile}. */
    @CalledByNative
    private static void closeIncognitoTabs(@JniType("Profile*") Profile profile) {
        IncognitoTabHostUtils.closeAllIncognitoTabsOnInitForProfile(profile);
    }
}
