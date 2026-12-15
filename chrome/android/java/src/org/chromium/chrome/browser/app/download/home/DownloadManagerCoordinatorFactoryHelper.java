// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.download.home;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.Context;

import org.chromium.base.Callback;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.download.DownloadMetrics;
import org.chromium.chrome.browser.download.DownloadStartupUtils;
import org.chromium.chrome.browser.download.DownloadUtils;
import org.chromium.chrome.browser.download.home.DownloadHelpPageLauncher;
import org.chromium.chrome.browser.download.home.DownloadManagerCoordinator;
import org.chromium.chrome.browser.download.home.DownloadManagerCoordinatorFactory;
import org.chromium.chrome.browser.download.home.DownloadManagerUiConfig;
import org.chromium.chrome.browser.download.items.OfflineContentAggregatorFactory;
import org.chromium.chrome.browser.download.settings.DownloadSettings;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.util.GlobalDiscardableReferencePool;
import org.chromium.components.offline_items_collection.OfflineItem;
import org.chromium.ui.modaldialog.ModalDialogManager;

/** A helper class to build and return an {@link DownloadManagerCoordinator}. */
@NullMarked
class DownloadManagerCoordinatorFactoryHelper {
    /**
     * Returns an instance of a {@link DownloadManagerCoordinator} to be used in the UI.
     *
     * @param activity The parent {@link Activity}.
     * @param profile The {@link Profile} associated with the downloads.
     * @param config A {@link DownloadManagerUiConfig} to provide configuration params.
     * @param snackbarManager The {@link SnackbarManager} that should be used to show snackbars.
     * @param modalDialogManager The {@link ModalDialogManager} that should be used to show dialog.
     * @return A new {@link DownloadManagerCoordinator} instance.
     */
    public static DownloadManagerCoordinator create(
            Activity activity,
            Profile profile,
            DownloadManagerUiConfig config,
            SnackbarManager snackbarManager,
            @Nullable ModalDialogManager modalDialogManager) {
        DownloadStartupUtils.ensureDownloadSystemInitialized(
                /* isFullBrowserStarted= */ true,
                /* isOffTheRecord= */ profile.isOffTheRecord());

        Callback<Context> settingsLaunchHelper =
                DownloadManagerCoordinatorFactoryHelper::settingsLaunchHelper;
        Callback<OfflineItem> openWithHandler =
                item -> {
                    if (item.filePath == null || item.mimeType == null) return;
                    DownloadUtils.openFileWithExternalApps(
                            item.filePath,
                            item.mimeType,
                            item.originalUrl != null ? item.originalUrl.getSpec() : null,
                            item.referrerUrl != null ? item.referrerUrl.getSpec() : null,
                            activity,
                            DownloadMetrics.OpenWithExternalAppsSource.DOWNLOAD_HOME_MENU);
                };

        DownloadHelpPageLauncher helpPageLauncher =
                assumeNonNull(ServiceLoaderUtil.maybeCreate(DownloadHelpPageLauncher.Factory.class))
                        .create(profile);

        return DownloadManagerCoordinatorFactory.create(
                activity,
                profile.getOriginalProfile(),
                config,
                new PrefetchEnabledSupplier(),
                settingsLaunchHelper,
                snackbarManager,
                modalDialogManager,
                helpPageLauncher,
                TrackerFactory.getTrackerForProfile(profile),
                new FaviconProviderImpl(profile),
                OfflineContentAggregatorFactory.get(),
                openWithHandler,
                GlobalDiscardableReferencePool.getReferencePool());
    }

    private static void settingsLaunchHelper(Context context) {
        SettingsNavigation settingsNavigation =
                SettingsNavigationFactory.createSettingsNavigation();
        settingsNavigation.startSettings(context, DownloadSettings.class);
    }
}
