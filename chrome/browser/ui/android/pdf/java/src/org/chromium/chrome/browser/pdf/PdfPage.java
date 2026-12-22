// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.pdf;

import android.app.Activity;
import android.net.Uri;
import android.os.SystemClock;
import android.text.TextUtils;

import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.native_page.BasicNativePage;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.chrome.browser.ui.native_page.NativePageHost;
import org.chromium.chrome.modules.on_demand.OnDemandModule;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

/** Native page that displays pdf file. */
@NullMarked
public class PdfPage extends BasicNativePage {
    @VisibleForTesting public final PdfCoordinatorInterface mPdfCoordinator;
    private final Tab mTab;
    private final String mDefaultTitle;
    private String mTitle;
    private String mUrl;
    private final boolean mIsIncognito;
    private boolean mIsDownloadSafe;
    private @Nullable Origin mInitiatorOrigin;
    private long mTransientDownloadStartTimestamp;

    /**
     * Create a new instance of the pdf page.
     *
     * @param host A NativePageHost to load urls.
     * @param tab The tab.
     * @param activity The current Activity.
     * @param url The pdf url, which could be a pdf link, content uri or file uri.
     * @param pdfInfo Information of the pdf.
     * @param defaultTitle Default title of the pdf page.
     * @param pdfFragmentViewTracker Tracks PdfViewerFragment's View to assign to the right PdfPage.
     */
    public PdfPage(
            NativePageHost host,
            Tab tab,
            Activity activity,
            String url,
            PdfInfo pdfInfo,
            String defaultTitle,
            PdfFragmentViewTracker pdfFragmentViewTracker) {
        super(host);
        mTab = tab;
        mDefaultTitle = defaultTitle;

        Profile profile = tab.getProfile();
        mIsIncognito = profile.isOffTheRecord();
        if (mIsIncognito) {
            // Bind the PDF stream lifetime to the Tab instead of the transient PdfPage view.
            PdfTabHelper.from(tab).setPdfUrl(url);
        }

        mIsDownloadSafe = pdfInfo.isDownloadSafe;
        mInitiatorOrigin = pdfInfo.initiatorOrigin;
        String decodedUrl = PdfUtils.decodePdfPageUrl(url);
        String filepath =
                pdfInfo.filepath == null
                        ? PdfUtils.getFilePathFromUrl(decodedUrl)
                        : pdfInfo.filepath;
        mTitle =
                pdfInfo.filename == null
                        ? PdfUtils.getFileNameFromUrl(decodedUrl, defaultTitle)
                        : pdfInfo.filename;
        mUrl = url;
        mPdfCoordinator =
                OnDemandModule.getImpl()
                        .getPdfEntryPoint()
                        .createPdfCoordinator(
                                host,
                                profile,
                                activity,
                                url,
                                filepath,
                                mTitle,
                                tab,
                                pdfFragmentViewTracker);
        initWithView(mPdfCoordinator.getView());
        // PDF is downloading when the filepath is null.
        if (filepath == null) {
            mTransientDownloadStartTimestamp = SystemClock.elapsedRealtime();
        }
    }

    @Override
    public String getTitle() {
        return mTitle;
    }

    @Override
    public String getUrl() {
        return mUrl;
    }

    @Override
    public void updateForUrl(String url) {
        super.updateForUrl(url);
        if (!PdfUtils.isReuseFragmentEnabled()) return;

        boolean sameUrl = TextUtils.equals(mUrl, url);
        // Only skip if the PDF is already loaded (or has a filepath pending initial load before
        // the view attaches) and has no unsaved changes. If there are unsaved edits, continue so
        // the reload confirmation dialog can prompt the user and reload the PDF if they choose to
        // discard their edits.
        if (sameUrl
                && !mPdfCoordinator.hasChanges()
                && (mPdfCoordinator.isPdfLoaded() || mPdfCoordinator.hasPendingLoad())) {
            return;
        }

        boolean localPdf = PdfUtils.isDownloadedPdf(url);
        if (!PdfUtils.isPdfUrlMatch(mUrl, url)) {
            mIsDownloadSafe = true;
        }
        mUrl = url;
        if (mIsIncognito && !sameUrl) {
            // Re-bind stream lifetime to the new URL because PdfTabHelper cleans itself up on
            // cross-PDF navigation.
            PdfTabHelper.from(mTab).setPdfUrl(url);
        }
        mPdfCoordinator.onUrlChanged(url);

        Runnable doUpdate =
                () -> {
                    mPdfCoordinator.resetLoadState();

                    // Note that only local PDF loading is handled here. Non-local ones are taken
                    // care of by DownloadController#onDownloadCompleted.
                    if (!localPdf) {
                        // A different transient PDF is being downloaded: show the default title
                        // until DownloadController#onDownloadCompleted provides the filename. Keep
                        // the title when the URL is unchanged, e.g. a freshly built page after
                        // reparenting or unfreezing already carries the filename from PdfInfo.
                        if (!sameUrl) {
                            mTitle = mDefaultTitle;
                            mTransientDownloadStartTimestamp = SystemClock.elapsedRealtime();
                        }
                        return;
                    }
                    mTransientDownloadStartTimestamp = 0;

                    // Use the URL encoded in |mUrl| if available i.e.
                    // chrome-native://pdf/link?url=...
                    String pageUrl = PdfUtils.decodePdfPageUrl(url);
                    String pdfUrl = pageUrl != null ? pageUrl : url;
                    String fileName = PdfUtils.getFileNameFromUrl(pdfUrl, "");
                    mTitle = TextUtils.isEmpty(fileName) ? mDefaultTitle : fileName;
                    mPdfCoordinator.onDownloadComplete(pdfUrl, fileName);
                };

        if (sameUrl && mPdfCoordinator.hasChanges()) {
            mPdfCoordinator.showReloadConfirmationDialog(doUpdate);
        } else {
            doUpdate.run();
        }
    }

    @Override
    public String getHost() {
        return UrlConstants.PDF_HOST;
    }

    @Override
    public boolean isPdf() {
        return true;
    }

    @Override
    public @Nullable String getCanonicalFilepath() {
        return mPdfCoordinator.getFilepath();
    }

    @Override
    public boolean isDownloadSafe() {
        return mIsDownloadSafe;
    }

    @Override
    public @Nullable Origin getInitiatorOrigin() {
        return mInitiatorOrigin;
    }

    @Override
    public void setInitiatorOrigin(@Nullable Origin initiatorOrigin) {
        mInitiatorOrigin = initiatorOrigin;
    }

    @Override
    public boolean hasUnsavedChanges() {
        return mPdfCoordinator.hasUnsavedChanges();
    }

    @Override
    public void destroy() {
        super.destroy();
        mTransientDownloadStartTimestamp = 0;
        if (PdfUtils.isInlinePdfV2Enabled()) {
            String filepath = mPdfCoordinator.getFilepath();
            if (!isPdfPageStillInUse()) {
                if (mIsIncognito) {
                    Uri uri = mPdfCoordinator.getUri();
                    if (uri != null) {
                        PdfContentProvider.removeContentUri(uri.toString());
                    }
                }
                PdfUtils.maybeDeleteTransientFile(filepath, mUrl);
            }
        }
        // Stream cleanup is now managed by PdfTabHelper based on Tab lifecycle
        // to support window swapping (drag and drop) without timers.
        mPdfCoordinator.destroy();
    }

    private boolean isPdfPageStillInUse() {
        if (mTab.isDestroyed() || mTab.isClosing()) {
            return false;
        }
        NativePage currentPage = mTab.getNativePage();
        // When the Tab swaps to a new PdfPage instance for the same URL (e.g. on reload or
        // non-reused navigation), currentPage != this evaluates to true. The underlying file
        // is still in use by the new page and should not be cleaned up.
        if (currentPage != null && currentPage != this) {
            return currentPage.isPdf() && PdfUtils.isPdfUrlMatch(currentPage.getUrl(), mUrl);
        }
        // When the Tab is detached from an Activity (e.g. during drag and drop tab reparenting
        // to a new window) or when the Tab is frozen in the background, the old
        // PdfPage is destroyed to save memory. However, the underlying file is still in use by
        // the Tab and should not be cleaned up as long as the Tab is still at the same PDF URL.
        if (mTab.isDetachedFromActivity() || mTab.isHidden()) {
            GURL tabUrl = mTab.getUrl();
            return tabUrl != null && PdfUtils.isPdfUrlMatch(tabUrl.getSpec(), mUrl);
        }
        return false;
    }

    @Override
    public void reload() {
        if (PdfUtils.isInlinePdfV2Enabled()) {
            String redownloadUrl = PdfUtils.getPdfReDownloadUrl(mUrl);
            // `redownloadUrl` can be null if the PDF is loaded from a local source (e.g., file://
            // or content://) instead of a web URL. If so, we call the existing flow to reload the
            // document by re-creating the fragment using the existing local file.
            if (redownloadUrl != null) {
                Runnable performRedownload =
                        () -> {
                            String filepath = mPdfCoordinator.getFilepath();
                            if (mIsIncognito) {
                                Uri uri = mPdfCoordinator.getUri();
                                if (uri != null) {
                                    PdfContentProvider.removeContentUri(uri.toString());
                                }
                            }
                            PdfUtils.maybeDeleteTransientFile(filepath, mUrl);
                            mPdfCoordinator.resetLoadState();
                            mTransientDownloadStartTimestamp = 0;
                            LoadUrlParams params = new LoadUrlParams(redownloadUrl);
                            params.setShouldReplaceCurrentEntry(true);
                            // Preserve the initiator origin so that the re-download keeps the
                            // SameSite cookie context of the navigation that opened this PDF.
                            params.setInitiatorOrigin(mInitiatorOrigin);
                            mHost.loadUrl(params, mIsIncognito);
                        };
                if (mPdfCoordinator.hasChanges()) {
                    mPdfCoordinator.showReloadConfirmationDialog(performRedownload);
                } else {
                    performRedownload.run();
                }
            } else {
                mPdfCoordinator.reload();
            }
        }
    }

    @Override
    public boolean shouldReusePage(@Nullable String curl, String nurl, boolean preferReuse) {
        if (!PdfUtils.isReuseFragmentEnabled()) return TextUtils.equals(curl, nurl);

        // For PDF page, we reuse NativePage by default, with 2 exceptions:
        // - When the current NativePage is frozen
        // - When the URL is reloaded on Activity restart.
        //
        // TODO(crbug.com/514819449): If downloading a non-local PDF takes longer, reusing
        //    NativePage keeps showing the old one, which could be perceived as failure in
        //    loading. Creating a new NativePage/Fragment can avoid it as it displays
        //    a spinner while download is progress.
        return !isFrozen() && !isLoadingAfterActivityRestarted(curl, nurl, preferReuse);
    }

    public boolean changeZoomLevel(boolean decrease) {
        return mPdfCoordinator.changeZoomLevel(decrease);
    }

    public boolean resetZoomLevel() {
        return mPdfCoordinator.resetZoomLevel();
    }

    private static boolean isLoadingAfterActivityRestarted(
            @Nullable String curl, String nurl, boolean preferReuse) {
        if (preferReuse) return false;

        String cdurl = PdfUtils.decodePdfPageUrl(curl);
        if (PdfUtils.isDownloadedPdf(nurl) && cdurl != null) {
            // Local pdf. Both new and old one are chrome-native://pdf/link?url=content://
            String ndurl = PdfUtils.decodePdfPageUrl(nurl);
            return ndurl != null && TextUtils.equals(cdurl, ndurl);
        } else {
            // Non-local pdf
            // 1) old chrome-native://pdflink?url=encoded(URL) vs. new: URL
            // 2) old URL == new URL, not for the scheme chrome-native://pdf/link?url=http..
            //     Upon activiy restart, the reloaded URL is not an encoded form.
            return curl != null
                    && (TextUtils.equals(cdurl, nurl)
                            || (!curl.startsWith(UrlConstants.PDF_URL)
                                    && TextUtils.equals(curl, nurl)));
        }
    }

    /**
     * Called after pdf download complete.
     *
     * @param pdfFileName The filename of the downloaded pdf document.
     * @param pdfFilePath The filepath of the downloaded pdf document.
     * @param isDownloadSafe Whether the pdf download is safe. Mixed-content download is considered
     *     unsafe.
     */
    public void onDownloadComplete(String pdfFileName, String pdfFilePath, boolean isDownloadSafe) {
        mTitle = pdfFileName;
        mIsDownloadSafe = isDownloadSafe;
        if (mTransientDownloadStartTimestamp > 0) {
            PdfUtils.recordPdfTransientDownloadTime(
                    SystemClock.elapsedRealtime() - mTransientDownloadStartTimestamp);
            mTransientDownloadStartTimestamp = 0;
        }
        mPdfCoordinator.onDownloadComplete(pdfFilePath, pdfFileName);
    }

    /** Called when the pdf download fails. */
    public void onDownloadFailed() {
        mTransientDownloadStartTimestamp = 0;
        mPdfCoordinator.onDownloadFailed();
    }

    /**
     * Show pdf specific find in page UI.
     *
     * @return whether the pdf specific find in page UI is shown.
     */
    public boolean findInPage() {
        return mPdfCoordinator.findInPage();
    }

    /**
     * Advances or reverses the active find-in-page match, activating the PDF find-in-page UI first
     * if it is not yet active.
     *
     * @param forward {@code true} to find the next match, {@code false} to find the previous match.
     * @return Whether the PDF find-in-page action was handled.
     */
    public boolean findNext(boolean forward) {
        return mPdfCoordinator.findNext(forward);
    }

    /**
     * Retrieve uri of the pdf document.
     *
     * @return Uri of the pdf document. The uri might be null if the pdf is downloading.
     */
    public @Nullable Uri getUri() {
        return mPdfCoordinator.getUri();
    }

    /**
     * Build structured data including content uri and grant permission.
     *
     * @param isWorkProfile Whether Chrome is running in the Android work profile.
     */
    public @Nullable String requestAssistContent(boolean isWorkProfile) {
        return mPdfCoordinator.requestAssistContent(getTitle(), isWorkProfile);
    }

    /**
     * Retrieve uri of the pdf document and grant permission to the target package.
     *
     * @param isWorkProfile Whether Chrome is running in the Android work profile.
     * @param targetPackage The package to grant access to. If null, the default assistant package
     *     will be used.
     */
    public @Nullable Uri getFileUri(boolean isWorkProfile, @Nullable String targetPackage) {
        return mPdfCoordinator.getFileUri(isWorkProfile, targetPackage);
    }

    @Override
    public void download() {
        mPdfCoordinator.download();
    }

    @Override
    public boolean onStartingPrint(Runnable onReady) {
        return mPdfCoordinator.onStartingPrint(onReady);
    }
}
