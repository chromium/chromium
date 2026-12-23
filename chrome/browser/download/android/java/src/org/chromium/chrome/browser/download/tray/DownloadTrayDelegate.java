// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.tray;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.components.offline_items_collection.OfflineItem;

/**
 * Actions the download tray needs from outside the download module, e.g. opening files, which
 * depends on {@code //chrome/android}.
 */
@NullMarked
public interface DownloadTrayDelegate {
    /** Opens a completed download. */
    void openItem(OfflineItem item);

    /**
     * Opens the full download history.
     *
     * @param isIncognito Whether to show the incognito profile's downloads.
     */
    void showDownloadManager(boolean isIncognito);

    /**
     * Asynchronously checks whether any completed downloads for {@code otrProfileId} have been
     * deleted outside Chrome, so stale rows are removed from the tray. No-op until that profile's
     * downloads have initialized (and for the regular profile, until history has loaded; the
     * startup check in {@code DownloadOfflineContentProvider} covers that window).
     *
     * @param otrProfileId The {@link OtrProfileId} to check, or null for the regular profile.
     */
    void checkForExternallyRemovedDownloads(@Nullable OtrProfileId otrProfileId);
}
