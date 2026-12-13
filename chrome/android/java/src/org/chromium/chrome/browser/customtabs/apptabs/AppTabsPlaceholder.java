// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs;

import org.chromium.base.UserData;
import org.chromium.base.UserDataHost;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;

/**
 * {@link UserData} marker attached to temporary placeholder {@link Tab}s used to keep a Tabbed
 * Custom Tab activity alive before a real tab is selected (for example, during grid-only Tab
 * Switcher launches).
 *
 * <p>Placeholder tabs are excluded from exit retirement so blank placeholder shards are never saved
 * to disk.
 */
@NullMarked
public final class AppTabsPlaceholder implements UserData {
    private static final Class<AppTabsPlaceholder> USER_DATA_KEY = AppTabsPlaceholder.class;
    private static final AppTabsPlaceholder INSTANCE = new AppTabsPlaceholder();

    private AppTabsPlaceholder() {}

    /** Marks {@code tab} as an app-tabs placeholder tab. */
    public static void mark(Tab tab) {
        if (tab.isDestroyed()) return;
        tab.getUserDataHost().setUserData(USER_DATA_KEY, INSTANCE);
    }

    /** Clears the app-tabs placeholder marker from {@code tab}, if present. */
    public static void clear(@Nullable Tab tab) {
        if (tab == null || tab.isDestroyed()) return;
        UserDataHost host = tab.getUserDataHost();
        if (host != null && host.getUserData(USER_DATA_KEY) != null) {
            host.removeUserData(USER_DATA_KEY);
        }
    }

    /** Returns whether {@code tab} is marked as an app-tabs placeholder tab. */
    public static boolean is(@Nullable Tab tab) {
        if (tab == null || tab.isDestroyed()) return false;
        UserDataHost host = tab.getUserDataHost();
        return host != null && host.getUserData(USER_DATA_KEY) != null;
    }
}
