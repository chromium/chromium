// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import android.app.Activity;
import android.net.Uri;

import org.chromium.base.supplier.SupplierUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.AsyncTabLauncher;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.native_page.BasicNativePage;
import org.chromium.chrome.browser.ui.native_page.NativePageHost;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.function.Supplier;

/** Native page for managing browsing history. */
@NullMarked
public class HistoryPage extends BasicNativePage {
    private static final String QUERY_PARAM_QUERY = "q";

    private HistoryManager mHistoryManager;
    private final String mTitle;

    /**
     * Create a new instance of the history page.
     *
     * @param profile The Profile of the current tab.
     * @param windowAndroid The current {@link WindowAndroid} showing the history UI.
     * @param activity The {@link Activity} used to get context and instantiate the {@link
     *     HistoryManager}.
     * @param host A NativePageHost to load URLs.
     * @param snackbarManager The {@link SnackbarManager} used to display snackbars.
     * @param bottomSheetController {@link BottomSheetController} object.
     * @param modalDialogManagerSupplier Supplies the {@link ModalDialogManager}.
     * @param activityResultTracker Tracker of activity results.
     * @param tabSupplier Supplies the current tab, null if the history UI will be shown in a
     *     separate activity.
     * @param url The URL used to address the HistoryPage.
     * @param backPressManager Manages back press handling.
     * @param regularAsyncTabLauncher Launcher for opening regular tabs asynchronously.
     * @param incognitoAsyncTabLauncher Launcher for opening incognito tabs asynchronously.
     * @param urlOpener Opens history URLs and full Chrome history from a separate activity.
     * @param criticalActionLinkoutLauncherFactory Creates the launcher of critical action linkouts.
     * @param signinAndHistorySyncActivityLauncher Launcher for sign-in and history sync.
     * @param deviceLockActivityLauncher Launcher for the device lock activity.
     */
    public HistoryPage(
            Profile profile,
            WindowAndroid windowAndroid,
            Activity activity,
            NativePageHost host,
            SnackbarManager snackbarManager,
            BottomSheetController bottomSheetController,
            Supplier<ModalDialogManager> modalDialogManagerSupplier,
            ActivityResultTracker activityResultTracker,
            Supplier<@Nullable Tab> tabSupplier,
            String url,
            BackPressManager backPressManager,
            AsyncTabLauncher regularAsyncTabLauncher,
            AsyncTabLauncher incognitoAsyncTabLauncher,
            HistoryUrlOpener urlOpener,
            CriticalActionLinkoutLauncher.Factory criticalActionLinkoutLauncherFactory,
            SigninAndHistorySyncActivityLauncher signinAndHistorySyncActivityLauncher,
            DeviceLockActivityLauncher deviceLockActivityLauncher) {
        super(host);

        Uri uri = Uri.parse(url);
        assert UrlConstants.HISTORY_HOST.equals(uri.getHost());

        mHistoryManager =
                new HistoryManager(
                        profile,
                        windowAndroid,
                        activity,
                        /* isSeparateActivity= */ false,
                        snackbarManager,
                        SupplierUtils.of(bottomSheetController),
                        modalDialogManagerSupplier,
                        activityResultTracker,
                        tabSupplier,
                        () -> new BrowsingHistoryBridge(profile),
                        new HistoryUmaRecorder(),
                        null,
                        /* shouldShowClearData= */ true,
                        /* launchedForApp= */ false,
                        /* showAppFilter= */ true,
                        ChromeFeatureList.isEnabled(ChromeFeatureList.ANDROID_HISTORY_CLUSTERING),
                        /* openHistoryItemCallback= */ null,
                        host::createEdgeToEdgePadAdjuster,
                        regularAsyncTabLauncher,
                        incognitoAsyncTabLauncher,
                        urlOpener,
                        criticalActionLinkoutLauncherFactory,
                        signinAndHistorySyncActivityLauncher,
                        deviceLockActivityLauncher);
        mTitle = host.getContext().getString(R.string.menu_history);

        String query = uri.getQueryParameter(QUERY_PARAM_QUERY);
        if (query != null) {
            mHistoryManager.setQuery(query);
        }

        initWithView(mHistoryManager.getView());

        setBackPressHandler(mHistoryManager, backPressManager);
    }

    @Override
    public String getTitle() {
        return mTitle;
    }

    @Override
    public String getHost() {
        return UrlConstants.HISTORY_HOST;
    }

    @Override
    public void updateForUrl(String url) {
        super.updateForUrl(url);
        Uri uri = Uri.parse(url);
        String query = uri.getQueryParameter(QUERY_PARAM_QUERY);
        if (query != null) {
            mHistoryManager.setQuery(query);
        }
    }

    @SuppressWarnings("NullAway")
    @Override
    public void destroy() {
        mHistoryManager.onDestroyed();
        mHistoryManager = null;
        super.destroy();
    }

    @Override
    public void reload() {
        if (mHistoryManager != null) {
            mHistoryManager.reload();
        }
    }

    public @Nullable HistoryManager getHistoryManagerForTesting() {
        return mHistoryManager;
    }
}
