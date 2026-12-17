// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.incognito;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHostUtils;
import org.chromium.chrome.browser.tabmodel.IncognitoTabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;

/**
 * Destroys incognito {@link Profile}s when the last incognito tab is destroyed.
 *
 * <p>Reacts to the presence or absence of incognito tabs.
 */
@NullMarked
public class IncognitoProfileDestroyer implements IncognitoTabModelObserver {
    private final TabModelSelector mTabModelSelector;

    /**
     * Creates an {@link IncognitoProfileDestroyer} that reacts to incognito tabs in a
     * given |tabModelSelector|.
     * @param tabModelSelector The {@link TabModelSelector} to observe
     */
    public static void observeTabModelSelector(TabModelSelector tabModelSelector) {
        tabModelSelector.addIncognitoTabModelObserver(
                new IncognitoProfileDestroyer(tabModelSelector));
    }

    IncognitoProfileDestroyer(TabModelSelector tabModelSelector) {
        mTabModelSelector = tabModelSelector;
    }

    @Override
    public void didBecomeEmpty() {
        Profile profile = mTabModelSelector.getModel(/* incognito= */ true).getProfile();
        if (profile != null && canDestroyProfile(profile)) {
            // Only delete the incognito profile if there are no incognito tabs open in any tab
            // model selector for this profile, as the profile is shared between them.
            ProfileManager.destroyWhenAppropriate(profile);
        }
    }

    /**
     * Returns whether {@code profile} is still alive and no live incognito tab host holds tabs or
     * has an active incognito tab model for it.
     */
    public static boolean canDestroyProfile(Profile profile) {
        return !profile.shutdownStarted()
                && !IncognitoTabHostUtils.doIncognitoTabsExistForProfile(profile)
                && !IncognitoTabHostUtils.isIncognitoTabModelActive(profile);
    }
}
