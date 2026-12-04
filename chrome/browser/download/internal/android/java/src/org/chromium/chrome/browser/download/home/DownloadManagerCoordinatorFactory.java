// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.home;

import android.app.Activity;
import android.content.Context;

import org.chromium.base.Callback;
import org.chromium.base.DiscardableReferencePool;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.offline_items_collection.OfflineContentProvider;
import org.chromium.components.offline_items_collection.OfflineItem;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.function.Supplier;

/** Factory class to build a DownloadManagerCoordinator instance. */
@NullMarked
public class DownloadManagerCoordinatorFactory {
    private DownloadManagerCoordinatorFactory() {}

    /**
     * Builds a {@link DownloadManagerCoordinatorImpl} instance. {@code originalProfile} must be the
     * original regular {@link Profile} (from {@link Profile#getOriginalProfile()}) so an ephemeral
     * off-the-record profile is not retained.
     */
    public static DownloadManagerCoordinator create(
            Activity activity,
            Profile originalProfile,
            DownloadManagerUiConfig config,
            Supplier<Boolean> exploreOfflineTabVisibilitySupplier,
            Callback<Context> settingsNavigation,
            SnackbarManager snackbarManager,
            ModalDialogManager modalDialogManager,
            DownloadHelpPageLauncher helpPageLauncher,
            Tracker tracker,
            FaviconProvider faviconProvider,
            OfflineContentProvider provider,
            Callback<OfflineItem> openWithHandler,
            DiscardableReferencePool discardableReferencePool) {
        return new DownloadManagerCoordinatorImpl(
                activity,
                originalProfile,
                config,
                exploreOfflineTabVisibilitySupplier,
                settingsNavigation,
                snackbarManager,
                modalDialogManager,
                helpPageLauncher,
                tracker,
                faviconProvider,
                provider,
                openWithHandler,
                discardableReferencePool);
    }
}
