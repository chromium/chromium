// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.pdf;

import android.content.ComponentName;
import android.content.ContentResolver;
import android.content.Context;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.SystemClock;
import android.os.ext.SdkExtensions;
import android.text.TextUtils;
import android.view.View;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;
import androidx.fragment.app.FragmentActivity;

import org.jni_zero.CalledByNative;

import org.chromium.base.ContentUriOwner;
import org.chromium.base.ContentUriUtils;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.chrome.browser.util.ChromeFileProvider;
import org.chromium.chrome.modules.on_demand.OnDemandModule;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.url.GURL;

import java.io.File;
import java.io.UnsupportedEncodingException;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.net.URLEncoder;
import java.util.List;
import java.util.Set;

/** Utilities for inline pdf support. */
@NullMarked
public class PdfUtils {
    @IntDef({
        PdfPageType.NONE,
        PdfPageType.TRANSIENT_SECURE,
        PdfPageType.LOCAL,
        PdfPageType.TRANSIENT_INSECURE
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface PdfPageType {
        int NONE = 0;
        int TRANSIENT_SECURE = 1;
        int LOCAL = 2;
        int TRANSIENT_INSECURE = 3;
    }

    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    @IntDef({
        PdfLoadResult.SUCCESS,
        PdfLoadResult.ERROR,
        PdfLoadResult.ABORT,
        PdfLoadResult.NUM_ENTRIES
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface PdfLoadResult {
        int SUCCESS = 0;
        int ERROR = 1;
        int ABORT = 2;

        int NUM_ENTRIES = 3;
    }

    // LINT.IfChange(PdfToolbarAction)
    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    @IntDef({
        PdfToolbarAction.OTHER,
        PdfToolbarAction.ZOOM_IN,
        PdfToolbarAction.ZOOM_OUT,
        PdfToolbarAction.FIT_TO_PAGE,
        PdfToolbarAction.FIT_TO_WIDTH,
        PdfToolbarAction.PAGE_NAVIGATION,
        PdfToolbarAction.PRINT,
        PdfToolbarAction.TWO_PAGE_VIEW,
        PdfToolbarAction.SINGLE_PAGE_VIEW,
        PdfToolbarAction.DOCUMENT_PROPERTIES,
        PdfToolbarAction.ANNOTATION,
        PdfToolbarAction.DOWNLOAD_ORIGINAL,
        PdfToolbarAction.DOWNLOAD_EDITED,
        PdfToolbarAction.NUM_ENTRIES
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface PdfToolbarAction {
        int OTHER = 0;
        int ZOOM_IN = 1;
        int ZOOM_OUT = 2;
        int FIT_TO_PAGE = 3;
        int FIT_TO_WIDTH = 4;
        int PAGE_NAVIGATION = 5;
        int PRINT = 6;
        int TWO_PAGE_VIEW = 7;
        int SINGLE_PAGE_VIEW = 8;
        int DOCUMENT_PROPERTIES = 9;
        int ANNOTATION = 10;
        int DOWNLOAD_ORIGINAL = 11;
        int DOWNLOAD_EDITED = 12;

        int NUM_ENTRIES = 13;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:AndroidPdfToolbarAction)

    // LINT.IfChange(PdfSelectionMenuItem)
    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    @IntDef({
        PdfSelectionMenuItem.OTHER,
        PdfSelectionMenuItem.SHARE,
        PdfSelectionMenuItem.WEB_SEARCH,
        PdfSelectionMenuItem.TRANSLATE,
        PdfSelectionMenuItem.NUM_ENTRIES
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface PdfSelectionMenuItem {
        int OTHER = 0;
        int SHARE = 1;
        int WEB_SEARCH = 2;
        int TRANSLATE = 3;

        int NUM_ENTRIES = 4;
    }
    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:AndroidPdfSelectionMenuItem)

    // LINT.IfChange(PdfHyperlinkClickResult)
    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    @IntDef({
        PdfHyperlinkClickResult.SUCCESS_LOAD_INITIATED,
        PdfHyperlinkClickResult.BLOCKED_INVALID_SCHEME,
        PdfHyperlinkClickResult.DEPRECATED_IGNORED_V2_DISABLED,
        PdfHyperlinkClickResult.NUM_ENTRIES
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface PdfHyperlinkClickResult {
        int SUCCESS_LOAD_INITIATED = 0;
        int BLOCKED_INVALID_SCHEME = 1;
        // Deprecated in M155 when link handling became ungated (https://crrev.com/c/8324527).
        int DEPRECATED_IGNORED_V2_DISABLED = 2;

        int NUM_ENTRIES = 3;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:AndroidPdfHyperlinkClickResult)

    // LINT.IfChange(AndroidPdfFrozenStateWhenDisplayed)
    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    @IntDef({
        AndroidPdfFrozenStateWhenDisplayed.NOT_FROZEN,
        AndroidPdfFrozenStateWhenDisplayed.FROZEN_NO_UNSAVED_CHANGES,
        AndroidPdfFrozenStateWhenDisplayed.FROZEN_WITH_UNSAVED_CHANGES,
        AndroidPdfFrozenStateWhenDisplayed.NUM_ENTRIES
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface AndroidPdfFrozenStateWhenDisplayed {
        int NOT_FROZEN = 0;
        int FROZEN_NO_UNSAVED_CHANGES = 1;
        int FROZEN_WITH_UNSAVED_CHANGES = 2;

        int NUM_ENTRIES = 3;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:AndroidPdfFrozenStateWhenDisplayed)

    private static final String TAG = "PdfUtils";
    private static final String PDF_LAUNCHER_ACTIVITY_ALIAS =
            "org.chromium.chrome.browser.document.PdfLauncherActivityAlias";
    private static final Set<String> TRANSIENT_PDF_SCHEMES =
            Set.of(
                    UrlConstants.HTTP_SCHEME,
                    UrlConstants.HTTPS_SCHEME,
                    UrlConstants.BLOB_SCHEME,
                    UrlConstants.DATA_SCHEME);
    private static final Set<String> PERMANENT_PDF_SCHEMES =
            Set.of(UrlConstants.CONTENT_SCHEME, UrlConstants.FILE_SCHEME);
    private static boolean sShouldOpenPdfInlineForTesting;
    private static @Nullable Boolean sInlinePdfV2EditEnabledForTesting;

    /**
     * Determines whether the navigation is to a pdf file.
     *
     * @param url The url of the navigation.
     * @param params The LoadUrlParams which might be null.
     * @return Whether the navigation is to a pdf file.
     */
    public static boolean isPdfNavigation(String url, @Nullable LoadUrlParams params) {
        String scheme = getDecodedScheme(url);
        if (scheme == null) {
            return false;
        }

        if (PERMANENT_PDF_SCHEMES.contains(scheme)) {
            return true;
        }
        if (TRANSIENT_PDF_SCHEMES.contains(scheme)) {
            return params != null && params.getIsPdf();
        }
        return false;
    }

    /**
     * Determines whether the navigation is to a permanent downloaded pdf file.
     *
     * @param url The url of the navigation.
     * @return Whether the navigation is to a permanent downloaded pdf file.
     */
    public static boolean isDownloadedPdf(String url) {
        String scheme = getDecodedScheme(url);
        if (scheme == null) {
            return false;
        }

        return PERMANENT_PDF_SCHEMES.contains(scheme);
    }

    private static @Nullable String getDecodedScheme(String url) {
        String decodedUrl = PdfUtils.decodePdfPageUrl(url);
        if (decodedUrl == null) {
            return null;
        }
        Uri uri = Uri.parse(decodedUrl);
        return uri.getScheme();
    }

    /**
     * Determines whether to open pdf inline.
     *
     * @param isIncognito Whether the current page is in an incognito mode.
     * @return Whether to open pdf inline.
     */
    @CalledByNative
    public static boolean shouldOpenPdfInline(boolean isIncognito) {
        if (sShouldOpenPdfInlineForTesting) return true;
        if (!isPlatformSupported()) return false;
        if (isIncognito) {
            return ChromeFeatureList.sInlinePdfV2Incognito.isEnabled();
        }
        return true;
    }

    private static boolean isPlatformSupported() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM) {
            return true;
        }
        return Build.VERSION.SDK_INT >= Build.VERSION_CODES.S
                && SdkExtensions.getExtensionVersion(Build.VERSION_CODES.S) >= 13;
    }

    /** Selectively updates whether Chrome is registered as a handler for PDF intents. */
    public static void updatePdfLauncherActivityEnabled() {
        PostTask.postTask(
                TaskTraits.BEST_EFFORT_MAY_BLOCK,
                () -> {
                    Context context = ContextUtils.getApplicationContext();
                    PackageManager packageManager = context.getPackageManager();
                    ComponentName pdfComponentName =
                            new ComponentName(context, PDF_LAUNCHER_ACTIVITY_ALIAS);

                    boolean isEnabled =
                            isPlatformSupportedForEdit()
                                    && ChromeFeatureList.sPdfLauncherActivity.isEnabled();
                    int newState =
                            isEnabled
                                    ? PackageManager.COMPONENT_ENABLED_STATE_ENABLED
                                    : PackageManager.COMPONENT_ENABLED_STATE_DISABLED;

                    try {
                        int currentState =
                                packageManager.getComponentEnabledSetting(pdfComponentName);
                        boolean isCurrentlyEnabled;
                        if (currentState == PackageManager.COMPONENT_ENABLED_STATE_DEFAULT) {
                            isCurrentlyEnabled =
                                    packageManager.getActivityInfo(
                                                    pdfComponentName,
                                                    PackageManager.MATCH_DISABLED_COMPONENTS)
                                            .enabled;
                        } else {
                            isCurrentlyEnabled =
                                    currentState == PackageManager.COMPONENT_ENABLED_STATE_ENABLED;
                        }
                        if (isCurrentlyEnabled == isEnabled) {
                            return;
                        }
                        packageManager.setComponentEnabledSetting(
                                pdfComponentName, newState, PackageManager.DONT_KILL_APP);
                    } catch (IllegalArgumentException | PackageManager.NameNotFoundException e) {
                        // The component might not be present in some test APKs.
                    }
                });
    }

    /**
     * Retrieve pdf specific information from NativePage.
     *
     * @param nativePage The NativePage being used to retrieve pdf information.
     * @return Pdf information including filename, filepath etc.
     */
    public static @Nullable PdfInfo getPdfInfo(@Nullable NativePage nativePage) {
        if (nativePage == null || !nativePage.isPdf()) {
            return null;
        }
        return new PdfInfo(
                nativePage.getTitle(),
                nativePage.getCanonicalFilepath(),
                nativePage.isDownloadSafe(),
                nativePage.getInitiatorOrigin());
    }

    static String getFileNameFromUrl(@Nullable String url, String defaultTitle) {
        if (url == null) {
            return defaultTitle;
        }
        Uri uri = Uri.parse(url);
        String scheme = uri.getScheme();
        assert scheme != null;
        assert TRANSIENT_PDF_SCHEMES.contains(scheme) || PERMANENT_PDF_SCHEMES.contains(scheme);
        String fileName = defaultTitle;
        if (scheme.equals(UrlConstants.CONTENT_SCHEME)) {
            String displayName = ContentUriUtils.maybeGetDisplayName(url);
            if (!TextUtils.isEmpty(displayName)) {
                fileName = displayName;
            }
        } else if (scheme.equals(UrlConstants.FILE_SCHEME)) {
            if (uri.getPath() != null) {
                File file = new File(uri.getPath());
                if (!file.getName().isEmpty()) {
                    fileName = file.getName();
                }
            }
        }
        return fileName;
    }

    static @Nullable String getFilePathFromUrl(@Nullable String url) {
        if (url == null) {
            return null;
        }
        GURL gurl = new GURL(url);
        if (getPdfPageTypeInternal(gurl, false) == PdfPageType.LOCAL) {
            return url;
        }
        return null;
    }

    /** Return the type of the pdf page. */
    public static @PdfPageType int getPdfPageType(@Nullable NativePage pdfPage) {
        if (pdfPage == null || !pdfPage.isPdf()) {
            return PdfPageType.NONE;
        }

        GURL url = new GURL(pdfPage.getUrl());
        return getPdfPageTypeInternal(url, pdfPage.isDownloadSafe());
    }

    private static @PdfPageType int getPdfPageTypeInternal(GURL url, boolean isDownloadSafe) {
        // The url may be encoded. Try to decode first.
        String scheme = getDecodedScheme(url.getSpec());
        // Get scheme from url directly if fail to decode.
        if (scheme == null) {
            scheme = url.getScheme();
        }

        if (scheme == null) {
            return PdfPageType.NONE;
        }
        if (TRANSIENT_PDF_SCHEMES.contains(scheme)) {
            return isDownloadSafe ? PdfPageType.TRANSIENT_SECURE : PdfPageType.TRANSIENT_INSECURE;
        }
        if (PERMANENT_PDF_SCHEMES.contains(scheme)) {
            return PdfPageType.LOCAL;
        }
        return PdfPageType.NONE;
    }

    static void setShouldOpenPdfInlineForTesting(boolean shouldOpenPdfInlineForTesting) {
        sShouldOpenPdfInlineForTesting = shouldOpenPdfInlineForTesting;
        ResettersForTesting.register(() -> sShouldOpenPdfInlineForTesting = false);
    }

    /**
     * Generates a content URI for accessing the PDF. For Incognito mode, it creates a secure,
     * thread-safe in-memory stream URI.
     *
     * @param pdfFilePath Path to the PDF file (might be a /proc/ path in Incognito).
     * @param pdfFileName Name of the PDF file.
     * @param tabId Unique identifier for the tab.
     * @param isIncognito Whether the request is in Incognito mode.
     * @return A Uri to access the PDF.
     */
    public static @Nullable Uri getContentUri(
            String pdfFilePath, String pdfFileName, String tabId, boolean isIncognito) {
        if (isIncognito) {
            Uri uri = Uri.parse(pdfFilePath);
            String scheme = uri.getScheme();
            if (UrlConstants.CONTENT_SCHEME.equals(scheme)
                    || UrlConstants.FILE_SCHEME.equals(scheme)) {
                // PDF androidx library accepts file or content URI for local PDF opened in
                // incognito.
                return uri;
            }
            return PdfContentProvider.registerStream(tabId, pdfFilePath, pdfFileName);
        } else {
            return getUriFromFilePath(pdfFilePath);
        }
    }

    @VisibleForTesting
    public static @Nullable Uri getUriFromFilePath(String pdfFilePath) {
        Uri uri = Uri.parse(pdfFilePath);
        String scheme = uri.getScheme();
        try {
            if (UrlConstants.CONTENT_SCHEME.equals(scheme)
                    || UrlConstants.FILE_SCHEME.equals(scheme)) {
                // PDF androidx library accepts file or content URI.
                return uri;
            } else {
                // Convert filepath to Uri for transient downloads.
                File file = new File(pdfFilePath);
                Uri fileUri = ChromeFileProvider.generateUri(file);
                if (fileUri != null) {
                    return fileUri.buildUpon()
                            .appendQueryParameter(
                                    "reload", String.valueOf(SystemClock.elapsedRealtime()))
                            .build();
                }
                return null;
            }
        } catch (IllegalArgumentException | NullPointerException e) {
            Log.e(TAG, "Couldn't generate Uri", e);
            return null;
        }
    }

    /**
     * Records the enumerated histogram Android.Pdf.FrozenStateWhenDisplayed for a native page that
     * is about to be displayed, e.g. when its tab is selected from the tab switcher or tab strip.
     *
     * <p>Nothing is recorded for pages that are not PDF pages. For a frozen PDF page the unsaved
     * changes state is the one captured when the page was frozen.
     *
     * @param nativePage The native page being displayed, or null if the tab has none.
     */
    public static void recordPdfFrozenStateWhenDisplayed(@Nullable NativePage nativePage) {
        if (nativePage == null || !nativePage.isPdf()) {
            return;
        }
        @AndroidPdfFrozenStateWhenDisplayed int state;
        if (!nativePage.isFrozen()) {
            state = AndroidPdfFrozenStateWhenDisplayed.NOT_FROZEN;
        } else {
            state =
                    nativePage.hasUnsavedChanges()
                            ? AndroidPdfFrozenStateWhenDisplayed.FROZEN_WITH_UNSAVED_CHANGES
                            : AndroidPdfFrozenStateWhenDisplayed.FROZEN_NO_UNSAVED_CHANGES;
        }
        RecordHistogram.recordEnumeratedHistogram(
                "Android.Pdf.FrozenStateWhenDisplayed",
                state,
                AndroidPdfFrozenStateWhenDisplayed.NUM_ENTRIES);
    }

    /**
     * Encode the download url and generate the pdf page url.
     *
     * @param downloadUrl The url which is interpreted as download.
     * @return The pdf page url including the encoded downloadUrl.
     */
    public static @Nullable String encodePdfPageUrl(String downloadUrl) {
        try {
            String pdfPageUrl =
                    UrlConstants.PDF_URL
                            + UrlConstants.PDF_URL_PARAM
                            + URLEncoder.encode(downloadUrl, "UTF-8");
            recordIsPdfDownloadUrlEncoded(true);
            return pdfPageUrl;
        } catch (UnsupportedEncodingException e) {
            recordIsPdfDownloadUrlEncoded(false);
            Log.e(TAG, "Unsupported encoding", e);
            return null;
        }
    }

    /**
     * Decode the pdf page url.
     *
     * @param originalUrl The url to be decoded.
     * @return the decoded download url; or null if the original url is not a pdf page url.
     */
    public static @Nullable String decodePdfPageUrl(@Nullable String originalUrl) {
        String decodedUrl = decodePdfPageUrlInternal(originalUrl);
        if (originalUrl != null && originalUrl.startsWith(UrlConstants.PDF_URL)) {
            recordIsPdfDownloadUrlDecoded(decodedUrl != null);
        }
        return decodedUrl;
    }

    private static @Nullable String decodePdfPageUrlInternal(@Nullable String originalUrl) {
        if (originalUrl == null || !originalUrl.startsWith(UrlConstants.PDF_URL)) {
            return null;
        }
        Uri uri = Uri.parse(originalUrl);
        try {
            // #getQueryParameter has already decoded the url.
            return uri.getQueryParameter(UrlConstants.PDF_URL_QUERY_PARAM);
        } catch (UnsupportedOperationException | NullPointerException e) {
            Log.e(TAG, "Unsupported encoding", e);
            return null;
        }
    }

    /**
     * Parse the page number from the "#page=N" fragment in the url, e.g.
     * "https://example.com/a.pdf#page=3". This is the de-facto way to link to a specific page of a
     * PDF and is supported by Chrome on other platforms. Returns the 1-based page number, or 0 if
     * the url has no valid "page" fragment.
     *
     * @param url The pdf url, which may be a wrapped pdf page url, a content/file uri, or an
     *     http(s) url.
     * @return The 1-based page number, or 0 if not specified.
     */
    public static int getPageNumberFromUrl(@Nullable String url) {
        if (url == null) {
            return 0;
        }
        // The fragment may live on the url directly, or on the original download url that is
        // encoded inside a wrapped pdf page url. Check the url first, then the decoded
        // download url.
        int pageNumber = parsePageNumberFromFragment(url);
        if (pageNumber == 0) {
            String decodedUrl = decodePdfPageUrlInternal(url);
            if (decodedUrl != null) {
                pageNumber = parsePageNumberFromFragment(decodedUrl);
            }
        }
        return pageNumber;
    }

    private static int parsePageNumberFromFragment(String url) {
        String encodedFragment;
        try {
            encodedFragment = Uri.parse(url).getEncodedFragment();
        } catch (Exception e) {
            return 0;
        }
        if (TextUtils.isEmpty(encodedFragment)) {
            return 0;
        }
        // The fragment uses the same "key=value&..." syntax as a query string, e.g.
        // "nameddest=chapter1&page=3&zoom=100", so reuse Uri's query parser instead of
        // splitting it manually.
        String page;
        try {
            page =
                    new Uri.Builder()
                            .encodedQuery(encodedFragment)
                            .build()
                            .getQueryParameter("page");
        } catch (UnsupportedOperationException e) {
            return 0;
        }
        if (page == null) {
            return 0;
        }
        try {
            int pageNumber = Integer.parseInt(page.trim());
            return pageNumber > 0 ? pageNumber : 0;
        } catch (NumberFormatException e) {
            return 0;
        }
    }

    /**
     * Extracts a valid HTTP(S) URL from a PDF page URL for re-downloading.
     *
     * <p>If the provided {@code originalUrl} is already a raw HTTP or HTTPS URL, it is returned
     * directly without decoding. Otherwise, this method decodes the encoded PDF page URL and
     * verifies that the resulting URL uses HTTP or HTTPS.
     *
     * <p>Warning: Because any HTTP(S) URL is allowed to pass through directly, this method does not
     * validate whether the URL actually points to a PDF resource. Callers must independently verify
     * that they are in a PDF context before using this method.
     *
     * @param originalUrl The original, potentially encoded, URL string to process.
     * @return The raw or decoded URL string if it is a valid HTTP(S) URL; {@code null} otherwise.
     */
    public static @Nullable String getPdfReDownloadUrl(@Nullable String originalUrl) {
        if (originalUrl == null) {
            return null;
        }

        if (originalUrl.startsWith(UrlConstants.HTTP_URL_PREFIX)
                || originalUrl.startsWith(UrlConstants.HTTPS_URL_PREFIX)) {
            return originalUrl;
        }

        String decodedUrl = decodePdfPageUrlInternal(originalUrl);
        if (decodedUrl == null) {
            return null;
        }

        if (decodedUrl.startsWith(UrlConstants.HTTP_URL_PREFIX)
                || decodedUrl.startsWith(UrlConstants.HTTPS_URL_PREFIX)) {
            return decodedUrl;
        }

        return null;
    }

    /**
     * Returns the URL to load to re-download the PDF for a committed navigation that did not show a
     * native page, or {@code null} if no re-download is needed.
     *
     * @param url The URL that was loaded.
     * @param isPdf Whether the navigation is for PDF content.
     */
    public static @Nullable String getPdfReDownloadUrlForNavigation(GURL url, boolean isPdf) {
        String urlSpec = url.getSpec();
        // This is restricted to HTTP(S) URLs specifically, as these are the only schemes that
        // necessitate a PDF re-download.
        if (isPdf) return getPdfReDownloadUrl(urlSpec);

        if (!UrlConstants.CHROME_NATIVE_SCHEME.equals(url.getScheme())
                || !UrlConstants.PDF_HOST.equals(url.getHost())) {
            return null;
        }

        String downloadUrl = getPdfReDownloadUrl(urlSpec);
        if (downloadUrl != null) return downloadUrl;

        // getPdfReDownloadUrl restricts to HTTP(S). Explicitly allow blob schemes since they are
        // ephemeral and require re-load.
        if (!ChromeFeatureList.sAndroidHandlePdfInIframe.isEnabled()) return null;

        String decodedUrl = decodePdfPageUrl(urlSpec);
        if (decodedUrl == null || !decodedUrl.startsWith(UrlConstants.BLOB_SCHEME + ":")) {
            return null;
        }
        return decodedUrl;
    }

    /**
     * Returns whether two PDF URLs (which may be raw HTTP(S)/content/file URLs or encoded {@code
     * chrome-native://pdf/...} URLs) refer to the same PDF document URL.
     *
     * <p>Note: This method only normalizes and compares the URLs; it does not verify whether the
     * URLs actually point to PDF resources. Callers are expected to ensure that the provided URLs
     * represent PDF documents.
     *
     * @param url1 The first URL to compare.
     * @param url2 The second URL to compare.
     * @return True if both URLs resolve to the same canonical URL; false otherwise (including if
     *     either URL is null).
     */
    public static boolean isPdfUrlMatch(@Nullable String url1, @Nullable String url2) {
        if (url1 == null || url2 == null) {
            return false;
        }
        if (TextUtils.equals(url1, url2)) {
            return true;
        }

        String decodedUrl1 = decodePdfPageUrlInternal(url1);
        String canonical1 = decodedUrl1 != null ? decodedUrl1 : url1;

        String decodedUrl2 = decodePdfPageUrlInternal(url2);
        String canonical2 = decodedUrl2 != null ? decodedUrl2 : url2;

        return TextUtils.equals(canonical1, canonical2);
    }

    /**
     * Encode content uri if it is PDF MIME type.
     *
     * @param uri The uri to be encoded.
     * @param context The {@link Context} to retrieve {@link ContentResolver}.
     * @return the encoded content uri if it is PDF MIME type; or null otherwise.
     */
    public static @Nullable String getEncodedContentUri(@Nullable String uri, Context context) {
        if (TextUtils.isEmpty(uri)
                || !UrlConstants.CONTENT_SCHEME.equals(Uri.parse(uri).getScheme())) {
            return null;
        }
        ContentResolver contentResolver = context.getContentResolver();
        String mimeType = contentResolver.getType(Uri.parse(uri));
        if (MimeTypeUtils.PDF_MIME_TYPE.equals(mimeType)) {
            return PdfUtils.encodePdfPageUrl(uri);
        }
        return null;
    }

    /** Collects all the View objects for PdfViewerFragment found after activity restart. */
    public static List<View> findAllPdfFragmentViews(FragmentActivity activity) {
        return OnDemandModule.getImpl().getPdfEntryPoint().findAllPdfFragmentViews(activity);
    }

    /**
     * Checks whether the inline PDF V2 feature is enabled.
     *
     * @return {@code true} if the inline PDF V2 feature is enabled, {@code false} otherwise.
     */
    public static boolean isInlinePdfV2Enabled() {
        if (!ChromeFeatures.InlinePdfV2.isEnabled()) {
            return false;
        }
        return isPlatformSupported();
    }

    /**
     * Checks whether the inline PDF V2 download feature is enabled.
     *
     * @return {@code true} if the inline PDF V2 download feature is enabled, {@code false}
     *     otherwise.
     */
    public static boolean isInlinePdfV2DownloadEnabled() {
        return isInlinePdfV2Enabled() && ChromeFeatureList.sInlinePdfV2Download.isEnabled();
    }

    /**
     * Checks whether form filling for inline PDF V2 feature is enabled.
     *
     * @return {@code true} if form filling for inline PDF V2 feature is enabled, {@code false}
     *     otherwise.
     */
    public static boolean isInlinePdfV2FormFillingEnabled() {
        return isInlinePdfV2Enabled() && ChromeFeatures.InlinePdfV2EnableFormFilling.getValue();
    }

    /**
     * Checks whether edit mode for inline PDF V2 feature is enabled.
     *
     * @return {@code true} if edit mode for inline PDF V2 feature is enabled, {@code false}
     *     otherwise.
     */
    public static boolean isInlinePdfV2EditEnabled() {
        if (sInlinePdfV2EditEnabledForTesting != null) {
            return sInlinePdfV2EditEnabledForTesting;
        }
        if (!isInlinePdfV2Enabled()) {
            return false;
        }
        return isPlatformSupportedForEdit();
    }

    // Android 15 (Vanilla Ice Cream / Extension 13) only supports read-only viewing.
    private static boolean isPlatformSupportedForEdit() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA) {
            return true;
        }
        return Build.VERSION.SDK_INT >= Build.VERSION_CODES.S
                && SdkExtensions.getExtensionVersion(Build.VERSION_CODES.S) >= 18;
    }

    static void setInlinePdfV2EditEnabledForTesting(
            @Nullable Boolean inlinePdfV2EditEnabledForTesting) {
        sInlinePdfV2EditEnabledForTesting = inlinePdfV2EditEnabledForTesting;
        ResettersForTesting.register(() -> sInlinePdfV2EditEnabledForTesting = null);
    }

    /** Returns {@code true} if {@link PdfViewFragment} is reused on activity restart. */
    public static boolean isReuseFragmentEnabled() {
        return ChromeFeatureList.sPdfReuseFragment.isEnabled();
    }

    public static void recordPdfLoad() {
        RecordHistogram.recordBooleanHistogram("Android.Pdf.DocumentLoad", true);
    }

    public static void recordToolbarAction(@PdfToolbarAction int action) {
        RecordHistogram.recordEnumeratedHistogram(
                "Android.Pdf.ToolbarAction", action, PdfToolbarAction.NUM_ENTRIES);
    }

    public static void recordDiscardAnnotations() {
        RecordUserAction.record("Android.Pdf.DiscardAnnotations");
    }

    public static void recordEditFabAction() {
        RecordUserAction.record("Android.Pdf.EditFab");
    }

    public static void recordSelectionMenuItem(@PdfSelectionMenuItem int menuItem) {
        RecordHistogram.recordEnumeratedHistogram(
                "Android.Pdf.SelectionMenuItem", menuItem, PdfSelectionMenuItem.NUM_ENTRIES);
    }

    public static void recordHyperlinkClickResult(@PdfHyperlinkClickResult int result) {
        RecordHistogram.recordEnumeratedHistogram(
                "Android.Pdf.Hyperlink.ClickResult", result, PdfHyperlinkClickResult.NUM_ENTRIES);
    }

    public static void recordPdfLoadResultDetail(@PdfLoadResult int loadResult) {
        RecordHistogram.recordEnumeratedHistogram(
                "Android.Pdf.DocumentLoadResult.Detail", loadResult, PdfLoadResult.NUM_ENTRIES);
    }

    public static void recordPdfLoadTimeFirstPaired(long duration) {
        RecordHistogram.recordTimesHistogram("Android.Pdf.DocumentLoadTime.FirstPaired", duration);
    }

    public static void recordPdfLoadInterval(long duration) {
        RecordHistogram.recordMediumTimesHistogram("Android.Pdf.DocumentLoadInterval", duration);
    }

    static void recordPdfTransientDownloadTime(long duration) {
        RecordHistogram.recordTimesHistogram("Android.Pdf.DownloadTime.Transient", duration);
    }

    public static void recordFindInPage(int findInPageCounts) {
        RecordHistogram.recordExactLinearHistogram(
                "Android.Pdf.FindInPageCounts", findInPageCounts, /* max= */ 9);
    }

    public static void recordIsWorkProfile(boolean isWorkProfile) {
        RecordHistogram.recordBooleanHistogram(
                "Android.Pdf.AssistContent.IsWorkProfile", isWorkProfile);
    }

    private static void recordIsPdfDownloadUrlEncoded(boolean encodeResult) {
        RecordHistogram.recordBooleanHistogram("Android.Pdf.DownloadUrlEncoded", encodeResult);
    }

    private static void recordIsPdfDownloadUrlDecoded(boolean decodeResult) {
        RecordHistogram.recordBooleanHistogram("Android.Pdf.DownloadUrlDecoded", decodeResult);
    }

    public static void recordIsUriNull(boolean isNull) {
        RecordHistogram.recordBooleanHistogram("Android.Pdf.UriIsNull", isNull);
    }

    public static void recordRecoveredFragmentUriMatches(boolean matches) {
        RecordHistogram.recordBooleanHistogram("Android.Pdf.RecoveredFragmentUriMatches", matches);
    }

    /**
     * Checks if the given URI is valid and safe for sharing with external applications.
     * Specifically, if the URI belongs to one of Chrome's internal content providers, we restrict
     * sharing to only designated safe paths (like downloaded PDFs).
     *
     * @param uri The URI to validate.
     * @param context The context to retrieve package and provider info.
     * @return True if the URI is safe for sharing, false otherwise.
     */
    public static boolean isUriSafeForSharing(@Nullable Uri uri, Context context) {
        if (uri == null) {
            return false;
        }

        String scheme = uri.getScheme();
        // Non-content URIs (like file:// or https://) are safe because they either rely on the OS
        // sandbox to restrict access (file://) or do not expose local files (https://).
        if (!UrlConstants.CONTENT_SCHEME.equals(scheme)) {
            return true;
        }

        String authority = uri.getAuthority();
        if (TextUtils.isEmpty(authority)) {
            return false;
        }

        @ContentUriOwner int owner = ContentUriUtils.resolveContentUriOwner(uri);
        if (owner != ContentUriOwner.EXPORTED_FROM_CURRENT_APP
                && owner != ContentUriOwner.NON_EXPORTED_FROM_CURRENT_APP) {
            return true;
        }

        // Legitimate Chrome-generated provider URIs never contain percent-encoding or userinfo
        // in their authority. Rejecting these blocks forged URIs that used encoding (such as %2E)
        // to bypass upstream string-based authority checks.
        String encodedAuthority = uri.getEncodedAuthority();
        if (TextUtils.isEmpty(encodedAuthority)
                || encodedAuthority.indexOf('%') >= 0
                || encodedAuthority.indexOf('@') >= 0) {
            return false;
        }

        // Chrome's main FileProvider (uses file_paths.xml). We only allow sharing from the
        // temporary PDF cache ("pdfs") and the public downloads folder ("downloads").
        // Sensitive directories like "passwords" or "cache" (net-export) are blocked.
        if (authority.endsWith(".FileProvider")) {
            List<String> pathSegments = uri.getPathSegments();
            if (pathSegments == null || pathSegments.size() < 2) {
                return false;
            }
            for (String segment : pathSegments) {
                if (TextUtils.isEmpty(segment) || ".".equals(segment) || "..".equals(segment)) {
                    return false;
                }
            }
            String firstSegment = pathSegments.get(0);
            return "pdfs".equals(firstSegment) || "downloads".equals(firstSegment);
        }

        // Chrome's custom DownloadFileProvider (used for SD cards).
        // It programmatically restricts access to download directories only. We whitelist
        // its valid path segments: "download" (primary storage fallback), "download_external"
        // (legacy SD card), and "external_volume" (Android R+ SD card).
        if (authority.endsWith(".DownloadFileProvider")) {
            List<String> pathSegments = uri.getPathSegments();
            if (pathSegments == null || pathSegments.size() != 1) {
                return false;
            }
            String fileParam = uri.getQueryParameter("file");
            if (TextUtils.isEmpty(fileParam)
                    || fileParam.equals("..")
                    || fileParam.contains("../")
                    || fileParam.contains("/..")) {
                return false;
            }
            String firstSegment = pathSegments.get(0);
            return "download".equals(firstSegment)
                    || "download_external".equals(firstSegment)
                    || "external_volume".equals(firstSegment);
        }

        // PdfContentProvider is a dedicated, unexported provider designed solely for serving
        // PDF content safely. All its paths are safe.
        if (authority.endsWith(".PdfContentProvider")) {
            return true;
        }

        // Fallback: block any other internal Chrome providers to prevent accidental exposure of
        // sensitive data (e.g. ChromeBrowserProvider).
        return false;
    }

    /**
     * Deletes the transient PDF file if the PDF is from a downloadable web URL.
     *
     * <p>Content URIs (e.g. incognito PDFs wrapped by PdfContentProvider) cannot be deleted
     * directly as files; their lifecycle is managed separately (see PdfPage#destroy()). We don't
     * check for "file://" because: 1. Transient files we download always use raw file paths. 2.
     * Local files (which may use "file://" or "content://") have a null redownloadUrl and are
     * skipped below.
     *
     * @param filepath The filepath of the transient PDF file.
     * @param url The native page URL or download URL of the PDF.
     */
    public static void maybeDeleteTransientFile(@Nullable String filepath, @Nullable String url) {
        if (filepath != null && !filepath.startsWith(UrlConstants.CONTENT_URL_PREFIX)) {
            String redownloadUrl = url != null ? getPdfReDownloadUrl(url) : null;
            if (redownloadUrl != null) {
                PostTask.postTask(
                        TaskTraits.BEST_EFFORT_MAY_BLOCK,
                        () -> {
                            try {
                                File file = new File(filepath);
                                if (file.exists()) {
                                    file.delete();
                                }
                            } catch (SecurityException ignored) {
                                // Ignore exceptions if the transient file cannot be deleted.
                            }
                        });
            }
        }
    }
}
