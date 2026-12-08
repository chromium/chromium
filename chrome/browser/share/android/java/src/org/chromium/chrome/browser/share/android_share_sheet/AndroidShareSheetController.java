// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.share.android_share_sheet;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.Context;
import android.graphics.Bitmap;
import android.net.Uri;
import android.os.SystemClock;
import android.text.TextUtils;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.TriState;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.printing.PrintingDelegate;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.share.ChromeCustomShareAction;
import org.chromium.chrome.browser.share.ChromeShareExtras;
import org.chromium.chrome.browser.share.ChromeShareExtras.DetailedContentType;
import org.chromium.chrome.browser.share.ShareContentTypeHelper;
import org.chromium.chrome.browser.share.ShareContentTypeHelper.ContentType;
import org.chromium.chrome.browser.share.ShareHelper;
import org.chromium.chrome.browser.share.link_to_text.LinkToTextCoordinator;
import org.chromium.chrome.browser.share.share_sheet.ChromeOptionShareCallback;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconUtils;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.browser_ui.share.ShareImageFileUtils;
import org.chromium.components.browser_ui.share.ShareParams;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;

import java.util.Set;
import java.util.function.Supplier;

/** Share sheet controller used to display Android share sheet. */
@NullMarked
public class AndroidShareSheetController implements ChromeOptionShareCallback {
    private static final String TAG = "AndroidShare";

    private static @Nullable Runnable sShowShareSheetHookForTesting;
    private final BottomSheetController mController;
    private final Supplier<@Nullable Tab> mTabProvider;
    private final Supplier<@Nullable TabModelSelector> mTabModelSelectorSupplier;
    private final Profile mProfile;
    private final @Nullable PrintingDelegate mPrintingDelegate;
    private final TabGroupSharingController mTabGroupSharingController;
    private final SigninAndHistorySyncActivityLauncher mSigninAndHistorySyncActivityLauncher;
    private final ActivityResultTracker mActivityResultTracker;
    private final MonotonicObservableSupplier<ModalDialogManager> mModalDialogManagerSupplier;
    private final SnackbarManager mSnackbarManager;
    private long mShareStartTime;

    private @Nullable LinkToTextCoordinator mLinkToTextCoordinator;
    private final DeviceLockActivityLauncher mDeviceLockActivityLauncher;

    /**
     * Construct the controller used to display Android share sheet, and show the share sheet.
     *
     * @param params The share parameters.
     * @param chromeShareExtras The extras not contained in {@code params}.
     * @param controller The {@link BottomSheetController} for the current activity.
     * @param tabProvider Supplier for the current activity tab.
     * @param tabModelSelectorSupplier Supplier for the {@link TabModelSelector}. Used to determine
     *     whether incognito mode is selected or not.
     * @param profile The current profile of the User.
     * @param printingDelegate Prints tabs, or null if printing is unavailable.
     * @param tabGroupSharingController Controller for handling tab group sharing action.
     * @param deviceLockActivityLauncher The launcher to start up the device lock page.
     * @param signinAndHistorySyncActivityLauncher The launcher for sign-in and history sync.
     * @param activityResultTracker The launcher to track activity results.
     * @param mModalDialogManagerSupplier The manager supplier for modal dialogs.
     * @param snackbarManager The manager for snackbars.
     */
    public static void showShareSheet(
            ShareParams params,
            ChromeShareExtras chromeShareExtras,
            BottomSheetController controller,
            Supplier<@Nullable Tab> tabProvider,
            Supplier<@Nullable TabModelSelector> tabModelSelectorSupplier,
            Profile profile,
            @Nullable PrintingDelegate printingDelegate,
            TabGroupSharingController tabGroupSharingController,
            DeviceLockActivityLauncher deviceLockActivityLauncher,
            SigninAndHistorySyncActivityLauncher signinAndHistorySyncActivityLauncher,
            ActivityResultTracker activityResultTracker,
            MonotonicObservableSupplier<ModalDialogManager> modalDialogManagerSupplier,
            SnackbarManager snackbarManager) {
        if (sShowShareSheetHookForTesting != null) {
            sShowShareSheetHookForTesting.run();
            return;
        }
        var newController =
                new AndroidShareSheetController(
                        controller,
                        tabProvider,
                        tabModelSelectorSupplier,
                        profile,
                        printingDelegate,
                        tabGroupSharingController,
                        deviceLockActivityLauncher,
                        signinAndHistorySyncActivityLauncher,
                        activityResultTracker,
                        modalDialogManagerSupplier,
                        snackbarManager);
        // If the current share is delegated to, once the link generation is complete, the call will
        // routes back to #showShareSheet eventually.
        if (!newController.processShareWithLinkToText(params, chromeShareExtras)) {
            newController.showShareSheetWithCustomAction(params, chromeShareExtras, true);
        }
    }

    public static void setShowShareSheetHookForTesting(Runnable hook) {
        sShowShareSheetHookForTesting = hook;
        ResettersForTesting.register(() -> sShowShareSheetHookForTesting = null);
    }

    /**
     * Construct the controller used to display Android share sheet.
     *
     * @param controller The {@link BottomSheetController} for the current activity.
     * @param tabProvider Supplier for the current activity tab.
     * @param tabModelSelectorSupplier Supplier for the {@link TabModelSelector}. Used to determine
     *     whether incognito mode is selected or not.
     * @param profile The current profile of the User.
     * @param printingDelegate Prints tabs, or null if printing is unavailable.
     * @param tabGroupSharingController Controller for handling tab group sharing action.
     * @param deviceLockActivityLauncher The launcher to start up the device lock page.
     * @param signinAndHistorySyncActivityLauncher The launcher for sign-in and history sync.
     * @param activityResultTracker The launcher to track activity results.
     * @param mModalDialogManagerSupplier The manager supplier for modal dialogs.
     * @param snackbarManager The manager for snackbars.
     */
    @VisibleForTesting
    AndroidShareSheetController(
            BottomSheetController controller,
            Supplier<@Nullable Tab> tabProvider,
            Supplier<@Nullable TabModelSelector> tabModelSelectorSupplier,
            Profile profile,
            @Nullable PrintingDelegate printingDelegate,
            TabGroupSharingController tabGroupSharingController,
            DeviceLockActivityLauncher deviceLockActivityLauncher,
            SigninAndHistorySyncActivityLauncher signinAndHistorySyncActivityLauncher,
            ActivityResultTracker activityResultTracker,
            MonotonicObservableSupplier<ModalDialogManager> modalDialogManagerSupplier,
            SnackbarManager snackbarManager) {
        mController = controller;
        mTabProvider = tabProvider;
        mTabModelSelectorSupplier = tabModelSelectorSupplier;
        mProfile = profile;
        mPrintingDelegate = printingDelegate;
        mTabGroupSharingController = tabGroupSharingController;
        mDeviceLockActivityLauncher = deviceLockActivityLauncher;
        mSigninAndHistorySyncActivityLauncher = signinAndHistorySyncActivityLauncher;
        mActivityResultTracker = activityResultTracker;
        mModalDialogManagerSupplier = modalDialogManagerSupplier;
        mSnackbarManager = snackbarManager;
    }

    @Override
    public void showThirdPartyShareSheet(
            ShareParams params, ChromeShareExtras chromeShareExtras, long shareStartTime) {
        mShareStartTime = shareStartTime;
        // When using Android share sheet, always have the custom actions available for the share
        // sheet. This is a workaround of share sheet triggered by share custom actions e.g. long
        // screenshot.
        showShareSheetWithCustomAction(params, chromeShareExtras, true);
    }

    @Override
    public void showShareSheet(
            ShareParams params, ChromeShareExtras chromeShareExtras, long shareStartTime) {
        mShareStartTime = shareStartTime;
        showShareSheetWithCustomAction(params, chromeShareExtras, true);
    }

    private void showShareSheetWithCustomAction(
            ShareParams params, ChromeShareExtras chromeShareExtras, boolean showCustomActions) {
        Profile profile = mProfile;
        TabModelSelector tabModelSelector = mTabModelSelectorSupplier.get();
        boolean isIncognito = tabModelSelector != null && tabModelSelector.isIncognitoSelected();
        Activity activity = assumeNonNull(params.getWindow().getActivity().get());
        ChromeCustomShareAction.Provider provider = null;

        String urlToShare = getUrlToShare(params, chromeShareExtras);
        // If an URL is not provided along with the image, use the content URL if it is provided.
        if (chromeShareExtras.isImage()
                && TextUtils.isEmpty(params.getUrl())
                && (chromeShareExtras.getDetailedContentType() != DetailedContentType.WEB_SHARE)) {
            params.setUrl(chromeShareExtras.getContentUrl().getSpec());
        }

        if (showCustomActions) {
            boolean isInMultiWindow = activity.isInMultiWindowMode();
            var actionProvider =
                    new AndroidCustomActionProvider(
                            params.getWindow().getActivity().get(),
                            params.getWindow(),
                            mTabProvider,
                            mController,
                            params,
                            mPrintingDelegate,
                            mTabGroupSharingController,
                            isIncognito,
                            this,
                            TrackerFactory.getTrackerForProfile(profile),
                            urlToShare,
                            profile,
                            chromeShareExtras,
                            isInMultiWindow,
                            mLinkToTextCoordinator,
                            mDeviceLockActivityLauncher,
                            mShareStartTime,
                            mSigninAndHistorySyncActivityLauncher,
                            mActivityResultTracker,
                            mModalDialogManagerSupplier,
                            mSnackbarManager);
            if (actionProvider.getCustomActions().size() > 0) {
                provider = actionProvider;
            }
        }

        // TODO(crbug.com/40063413): Maybe fallback to Chrome's share sheet properly.
        if (provider == null) {
            Log.i(TAG, "No custom actions provided.");
        }

        if (!isLinkSharing(params, chromeShareExtras)) {
            ShareHelper.shareWithSystemShareSheetUi(
                    params, profile, chromeShareExtras.saveLastUsed(), provider);
            return;
        }

        ChromeCustomShareAction.Provider finalProvider = provider;

        if (params.getPreviewImageUri() != null) {
            ShareHelper.shareWithSystemShareSheetUi(
                    params, profile, chromeShareExtras.saveLastUsed(), finalProvider);
            return;
        }

        long iconPrepStartTime = SystemClock.elapsedRealtime();
        Callback<Uri> shareWithPreviewUri =
                (uri) -> {
                    RecordHistogram.recordTimesHistogram(
                            "Sharing.PreparePreviewFaviconDuration",
                            SystemClock.elapsedRealtime() - iconPrepStartTime);
                    params.setPreviewImageUri(uri);
                    ShareHelper.shareWithSystemShareSheetUi(
                            params, profile, chromeShareExtras.saveLastUsed(), finalProvider);
                };

        if (params.getPreviewImageBitmap() != null) {
            getUriForPreviewImage(params.getPreviewImageBitmap(), shareWithPreviewUri);
            return;
        }

        preparePreviewFavicon(
                activity, profile, assertNonNull(params.getUrl()), shareWithPreviewUri);
    }

    /**
     * Create a link to text coordinator and show the share sheet with a generated link to the text.
     *
     * @param params The original {@link ShareParams} for sharing the highlight text.
     * @param chromeShareExtras The original {@link ChromeShareExtras} for sharing the highlight
     *     text.
     * @return Whether this share is process through a {@link LinkToTextCoordinator}.
     */
    private boolean processShareWithLinkToText(
            ShareParams params, ChromeShareExtras chromeShareExtras) {
        if (chromeShareExtras.getDetailedContentType() != DetailedContentType.HIGHLIGHTED_TEXT
                || mTabProvider.get() == null) {
            return false;
        }

        // If link to text generate is already populated, this means the share has already handled
        // by mLinkToTextCoordinator. We don't have to go through such routing again.
        if (params.getLinkToTextSuccessful() != TriState.NOT_SET) {
            return false;
        }

        assert mLinkToTextCoordinator == null : "LinkToTextCoordinator is already created!";
        mLinkToTextCoordinator =
                new LinkToTextCoordinator(
                        assertNonNull(mTabProvider.get()),
                        this,
                        chromeShareExtras,
                        SystemClock.elapsedRealtime(),
                        assertNonNull(params.getUrl()),
                        // TODO(crbug.com/592802825): Restore assertNonNull once highlight re-share
                        // extracts text before calling ShareDelegate.share().
                        params.getText() != null ? params.getText() : "",
                        /* includeOriginInTitle= */ true);
        mLinkToTextCoordinator.shareLinkToText();
        return true;
    }

    private static void preparePreviewFavicon(
            Context context, Profile profile, String pageUrl, Callback<Uri> onUriReady) {
        int size = ShareHelper.getTextPreviewImageSizePx(context.getResources());
        FaviconHelper faviconHelper = new FaviconHelper();
        faviconHelper.getLocalFaviconImageForURL(
                profile,
                new GURL(pageUrl),
                size,
                /* fallbackToHost= */ true,
                (Bitmap icon, GURL iconUrl) -> {
                    onFaviconRetrieved(context, icon, size, onUriReady);
                    faviconHelper.destroy();
                });
    }

    private static void onFaviconRetrieved(
            Context context, Bitmap bitmap, int size, Callback<Uri> onImageUriAvailable) {
        // If bitmap is not provided, fallback to the globe placeholder icon.
        if (bitmap == null) {
            bitmap =
                    FaviconUtils.createGenericFaviconBitmap(
                            context, size, context.getColor(R.color.modern_white));
        }
        getUriForPreviewImage(bitmap, onImageUriAvailable);
    }

    private static void getUriForPreviewImage(Bitmap bitmap, Callback<Uri> onImageUriAvailable) {
        String fileName = String.valueOf(System.currentTimeMillis());
        ShareImageFileUtils.generateTemporaryUriFromBitmap(fileName, bitmap, onImageUriAvailable);
    }

    private static boolean isLinkSharing(ShareParams params, ChromeShareExtras chromeShareExtras) {
        if (chromeShareExtras.getDetailedContentType() == DetailedContentType.HIGHLIGHTED_TEXT) {
            return false;
        }
        @ContentType
        Set<Integer> contents = ShareContentTypeHelper.getContentTypes(params, chromeShareExtras);
        return contents.contains(ContentType.LINK_PAGE_VISIBLE)
                || contents.contains(ContentType.LINK_PAGE_NOT_VISIBLE);
    }

    /** Get the URL to share either from ShareParams or ChromeShareExtras. */
    private static String getUrlToShare(
            ShareParams shareParams, ChromeShareExtras chromeShareExtras) {
        if (!TextUtils.isEmpty(shareParams.getUrl())) {
            return shareParams.getUrl();
        }
        if (!chromeShareExtras.getImageSrcUrl().isEmpty()) {
            return chromeShareExtras.getImageSrcUrl().getSpec();
        }
        return chromeShareExtras.getContentUrl().getSpec();
    }
}
