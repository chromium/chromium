// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.home;

import android.content.Context;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.profiles.Profile;

/**
 * Helper for launching a Help Center article on behalf of Download Home for a given {@link
 * Profile}.
 */
@NullMarked
public interface DownloadHelpPageLauncher {
    /** Factory for creating {@link DownloadHelpPageLauncher} instances. */
    interface Factory {
        /**
         * Creates a {@link DownloadHelpPageLauncher} scoped to the given profile.
         *
         * @param profile The {@link Profile} associated with Download Home.
         * @return A {@link DownloadHelpPageLauncher} for opening help articles.
         */
        DownloadHelpPageLauncher create(Profile profile);
    }

    /**
     * Opens the URL in a Chrome Custom Tab.
     *
     * @param context The application context.
     * @param url The URL to open.
     */
    void openUrl(Context context, String url);
}
