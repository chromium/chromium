// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabwindow;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.tabmodel.AsyncTabParamsManagerSingleton;
import org.chromium.chrome.browser.app.tabmodel.DefaultTabModelSelectorFactory;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabwindow.ProfileTabWindowLookup;
import org.chromium.chrome.browser.tabwindow.TabModelSelectorFactory;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tabwindow.TabWindowManagerFactory;

/** Glue-level singleton instance of {@link TabWindowManager}. */
@NullMarked
public class TabWindowManagerSingleton {
    private static @Nullable TabWindowManager sInstance;
    private static @Nullable TabModelSelectorFactory sSelectorFactoryForTesting;

    /** Returns the singleton instance if it has already been created, or null otherwise. */
    public static @Nullable TabWindowManager getInstanceIfCreated() {
        ThreadUtils.assertOnUiThread();
        return sInstance;
    }

    /** Returns the singleton instance of {@link TabWindowManager}. */
    public static TabWindowManager getInstance() {
        ThreadUtils.assertOnUiThread();
        if (sInstance == null) {
            int maxSelectors = MultiWindowUtils.getMaxInstances();
            TabModelSelectorFactory selectorFactory =
                    sSelectorFactoryForTesting == null
                            ? new DefaultTabModelSelectorFactory()
                            : sSelectorFactoryForTesting;
            sInstance =
                    TabWindowManagerFactory.createInstance(
                            selectorFactory,
                            AsyncTabParamsManagerSingleton.getInstance(),
                            maxSelectors);
        }
        return sInstance;
    }

    /**
     * Returns a {@link ProfileTabWindowLookup} scoped to {@code profile} backed by the singleton
     * {@link TabWindowManager}.
     *
     * @param profile The {@link Profile} to scope queries to.
     */
    public static ProfileTabWindowLookup getForProfile(Profile profile) {
        return getInstance().forProfile(profile);
    }

    /**
     * Allows overriding the default {@link TabModelSelectorFactory} with another one. Typically for
     * testing.
     *
     * @param factory A {@link TabModelSelectorFactory} instance.
     */
    public static void setTabModelSelectorFactoryForTesting(TabModelSelectorFactory factory) {
        ThreadUtils.assertOnUiThread();
        assert sInstance == null;
        sSelectorFactoryForTesting = factory;
    }

    public static void setTabWindowManagerForTesting(TabWindowManager manager) {
        ThreadUtils.assertOnUiThread();
        if (sInstance != null && sInstance != manager) {
            TabWindowManagerFactory.destroyForTesting(sInstance);
        }
        sInstance = manager;
        ResettersForTesting.register(
                () ->
                        ThreadUtils.runOnUiThreadBlocking(
                                TabWindowManagerSingleton::resetTabModelSelectorFactoryForTesting));
    }

    public static void resetTabModelSelectorFactoryForTesting() {
        ThreadUtils.assertOnUiThread();
        if (sInstance != null) {
            TabWindowManagerFactory.destroyForTesting(sInstance);
            sInstance = null;
        }
        sSelectorFactoryForTesting = null;
    }
}
