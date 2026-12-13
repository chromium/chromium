// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs;

import android.text.TextUtils;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/** Account ID helpers shared by Tabbed Custom Tabs. */
@NullMarked
public final class TabbedCctAccountUtils {
    private TabbedCctAccountUtils() {}

    /**
     * Returns whether two Tabbed Custom Tabs account IDs are for the same account. A null or empty
     * account ID means the client app's default account.
     */
    public static boolean isSameAccount(
            @Nullable String accountId, @Nullable String otherAccountId) {
        return TextUtils.equals(normalize(accountId), normalize(otherAccountId));
    }

    private static @Nullable String normalize(@Nullable String accountId) {
        return TextUtils.isEmpty(accountId) ? null : accountId;
    }
}
