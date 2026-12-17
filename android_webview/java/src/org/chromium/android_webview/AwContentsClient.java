// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Picture;
import android.net.Uri;
import android.net.http.SslError;
import android.os.Looper;
import android.os.Message;
import android.provider.Browser;
import android.text.TextUtils;
import android.view.KeyEvent;
import android.view.View;
import android.webkit.WebChromeClient;

import androidx.annotation.IntDef;
import androidx.annotation.Nullable;

import org.chromium.android_webview.common.AwFeatureMap;
import org.chromium.android_webview.common.AwFeatures;
import org.chromium.android_webview.common.Lifetime;
import org.chromium.android_webview.permission.AwPermissionRequest;
import org.chromium.android_webview.safe_browsing.AwSafeBrowsingResponse;
import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.blink.mojom.ViewportFit;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.embedder_support.util.WebResourceResponseInfo;
import org.chromium.content_public.common.ContentUrlConstants;
import org.chromium.device.mojom.ScreenOrientationLockType;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.security.Principal;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.Map;
import java.util.regex.Pattern;

/**
 * Base-class that an AwContents embedder derives from to receive callbacks. For any other callbacks
 * we need to make transformations of (e.g. adapt parameters or perform filtering) we can provide
 * final overrides for methods here, and then introduce new abstract methods that the our own client
 * must implement. i.e.: all methods in this class should either be final, or abstract.
 */
@Lifetime.WebView
public abstract class AwContentsClient {

    // LINT.IfChange(SendIntentState)
    @IntDef({
        SendIntentState.SKIPPED,
        SendIntentState.INVOKED,
        SendIntentState.ACTIVITY_STARTED,
        SendIntentState.MAX_VALUE
    })
    private @interface SendIntentState {
        // These values are persisted to logs. Entries should not be renumbered and
        // numeric values should never be reused.
        int SKIPPED = 0;
        int INVOKED = 1;
        int ACTIVITY_STARTED = 2;
        int MAX_VALUE = ACTIVITY_STARTED;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:WebViewSendIntentState)

    private static final String TAG = "AwContentsClient";
    private final AwContentsClientCallbackHelper mCallbackHelper;

    // Last background color reported from the renderer. Holds the sentinal value INVALID_COLOR
    // if not valid.
    private int mCachedRendererBackgroundColor = INVALID_COLOR;
    // Holds the last known page title. {@link ContentViewClient#onUpdateTitle} is unreliable,
    // particularly for navigating backwards and forwards in the history stack. Instead, the last
    // known document title is kept here, and the clients gets updated whenever the value has
    // actually changed. Blink also only sends updates when the document title have changed,
    // so behaviours are consistent.
    private String mTitle = "";

    private static final int INVALID_COLOR = 0;

    private static final Pattern FILE_ANDROID_ASSET_PATTERN =
            Pattern.compile("^file:///android_(asset|res)/.*");

    // A mask of flags that are safe for untrusted content to use when starting an Activity.
    // This list is not exhaustive and flags not listed here are not necessarily unsafe.
    private static final int ALLOWED_INTENT_FLAGS =
            Intent.FLAG_EXCLUDE_STOPPED_PACKAGES
                    | Intent.FLAG_ACTIVITY_CLEAR_TOP
                    | Intent.FLAG_ACTIVITY_SINGLE_TOP
                    | Intent.FLAG_ACTIVITY_MATCH_EXTERNAL
                    | Intent.FLAG_ACTIVITY_NEW_TASK
                    | Intent.FLAG_ACTIVITY_MULTIPLE_TASK
                    | Intent.FLAG_ACTIVITY_NEW_DOCUMENT
                    | Intent.FLAG_ACTIVITY_RETAIN_IN_RECENTS
                    | Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT;

    public AwContentsClient() {
        this(Looper.myLooper());
    }

    /** See {@link android.webkit.WebChromeClient}. */
    public interface CustomViewCallback {
        /** See {@link android.webkit.WebChromeClient}. */
        void onCustomViewHidden();
    }

    // Alllow injection of the callback thread, for testing.
    public AwContentsClient(Looper looper) {
        try (DualTraceEvent e = DualTraceEvent.scoped("AwContentsClient.constructorOneArg")) {
            mCallbackHelper = new AwContentsClientCallbackHelper(looper, this);
        }
    }

    final AwContentsClientCallbackHelper getCallbackHelper() {
        return mCallbackHelper;
    }

    final int getCachedRendererBackgroundColor() {
        assert isCachedRendererBackgroundColorValid();
        return mCachedRendererBackgroundColor;
    }

    final boolean isCachedRendererBackgroundColorValid() {
        return mCachedRendererBackgroundColor != INVALID_COLOR;
    }

    final void onBackgroundColorChanged(int color) {
        // Avoid storing the sentinal INVALID_COLOR (note that both 0 and 1 are both
        // fully transparent so this transpose makes no visible difference).
        mCachedRendererBackgroundColor = color == INVALID_COLOR ? 1 : color;
    }

    // --------------------------------------------------------------------------------------------
    //             WebView specific methods that map directly to WebViewClient / WebChromeClient
    // --------------------------------------------------------------------------------------------

    /** Allow default implementations in chromium code. */
    public abstract boolean hasWebViewClient();

    public abstract void getVisitedHistory(Callback<String[]> callback);

    public abstract void doUpdateVisitedHistory(String url, boolean isReload);

    public abstract void onProgressChanged(int progress);

    public abstract WebResourceResponseInfo shouldInterceptRequest(AwWebResourceRequest request);

    public abstract boolean shouldOverrideKeyEvent(KeyEvent event);

    public abstract boolean shouldOverrideUrlLoading(AwWebResourceRequest request);

    public abstract void onLoadResource(String url);

    public abstract void onUnhandledKeyEvent(KeyEvent event);

    public abstract boolean onConsoleMessage(AwConsoleMessage consoleMessage);

    public abstract void onReceivedHttpAuthRequest(
            AwHttpAuthHandler handler, String host, String realm);

    public abstract void onReceivedSslError(Callback<Boolean> callback, SslError error);

    public abstract void onReceivedClientCertRequest(
            AwContentsClientBridge.ClientCertificateRequestCallback callback,
            String[] keyTypes,
            Principal[] principals,
            String host,
            int port);

    public abstract void onReceivedLoginRequest(String realm, String account, String args);

    public abstract void onFormResubmission(Message dontResend, Message resend);

    public abstract void onDownloadStart(
            String url,
            String userAgent,
            String contentDisposition,
            String mimeType,
            long contentLength);

    public final boolean shouldIgnoreNavigation(
            Context context,
            String url,
            boolean isOutermostMainFrame,
            boolean hasUserGesture,
            @Nullable HashMap<String, String> requestHeaders,
            boolean isRedirect) {
        AwContentsClientCallbackHelper.CancelCallbackPoller poller =
                mCallbackHelper.getCancelCallbackPoller();
        if (poller != null && poller.shouldCancelAllCallbacks()) return false;

        if (hasWebViewClient()) {
            recordSendBrowsingIntentState(SendIntentState.SKIPPED);
            // Note: only GET requests can be overridden, so we hardcode the method.
            AwWebResourceRequest request =
                    new AwWebResourceRequest(
                            url,
                            isOutermostMainFrame,
                            hasUserGesture,
                            isRedirect,
                            "GET",
                            requestHeaders);
            return shouldOverrideUrlLoading(request);
        }

        return sendBrowsingIntent(context, url, hasUserGesture, isRedirect);
    }

    private static boolean sendBrowsingIntent(
            Context context, String url, boolean hasUserGesture, boolean isRedirect) {
        recordSendBrowsingIntentState(SendIntentState.INVOKED);
        if (!hasUserGesture && !isRedirect) {
            Log.w(TAG, "Denied starting an intent without a user gesture, URI %s", url);
            return true;
        }

        // Treat some URLs as internal, always open them in the WebView:
        // * about: scheme URIs
        // * chrome:// scheme URIs
        // * file:///android_asset/ or file:///android_res/ URIs
        if (url.startsWith(ContentUrlConstants.ABOUT_URL_SHORT_PREFIX)
                || url.startsWith(UrlConstants.CHROME_URL_PREFIX)
                || FILE_ANDROID_ASSET_PATTERN.matcher(url).matches()) {
            return false;
        }

        Intent intent;
        // Perform generic parsing of the URI to turn it into an Intent.
        try {
            intent = Intent.parseUri(url, Intent.URI_INTENT_SCHEME);
        } catch (Exception ex) {
            Log.w(TAG, "Bad URI %s", url, ex);
            return false;
        }
        // Sanitize the Intent, ensuring web pages can not bypass browser
        // security (only access to BROWSABLE activities).
        intent.setFlags(intent.getFlags() & ALLOWED_INTENT_FLAGS);
        intent.addCategory(Intent.CATEGORY_BROWSABLE);
        intent.setComponent(null);

        // Intent Selectors allow intents to bypass the intent filter and potentially send apps URIs
        // they were not expecting to handle. https://crbug.com/1254422
        intent.setSelector(null);

        // Pass the package name as application ID so that the intent from the
        // same application can be opened in the same tab.
        intent.putExtra(Browser.EXTRA_APPLICATION_ID, context.getPackageName());

        // Check whether the context is activity context.
        if (ContextUtils.activityFromContext(context) == null) {
            Log.w(TAG, "Cannot call startActivity on non-activity context.");
            return false;
        }

        try {
            recordSendBrowsingIntentState(SendIntentState.ACTIVITY_STARTED);
            context.startActivity(intent);
            return true;
        } catch (ActivityNotFoundException ex) {
            Log.w(TAG, "No application can handle %s", url);
        } catch (SecurityException ex) {
            // This can happen if the Activity is exported="true", guarded by a permission, and sets
            // up an intent filter matching this intent. This is a valid configuration for an
            // Activity, so instead of crashing, we catch the exception and do nothing. See
            // https://crbug.com/808494 and https://crbug.com/889300.
            Log.w(TAG, "SecurityException when starting intent for %s", url);
        }

        return false;
    }

    private static void recordSendBrowsingIntentState(@SendIntentState int activityStarted) {
        RecordHistogram.recordEnumeratedHistogram(
                "Android.WebView.SendBrowsingIntent",
                activityStarted,
                SendIntentState.MAX_VALUE + 1);
    }

    public static Uri[] parseFileChooserResult(int resultCode, Intent intent) {
        if (resultCode == Activity.RESULT_CANCELED) {
            return null;
        }
        Uri result = intent == null || resultCode != Activity.RESULT_OK ? null : intent.getData();

        Uri[] uris = null;
        if (result != null) {
            uris = new Uri[1];
            uris[0] = result;
        }
        return uris;
    }

    /** Type adaptation class for {@link android.webkit.FileChooserParams}. */
    public static class FileChooserParamsImpl {
        private final int mMode;
        private final boolean mOpenWritable;
        private final String mAcceptTypes;
        private final String mTitle;
        private final String mDefaultFilename;
        private final boolean mCapture;
        private static final Map<String, String> sAcceptTypesMapping;

        // TODO(crbug.com/40101963): Use WebChromeClient.FileChooserParams.MODE_* when available.
        @IntDef({Mode.OPEN, Mode.OPEN_MULTIPLE, Mode.OPEN_FOLDER, Mode.SAVE})
        @Retention(RetentionPolicy.SOURCE)
        public @interface Mode {
            int OPEN = 0;
            int OPEN_MULTIPLE = 1;
            int OPEN_FOLDER = 2;
            int SAVE = 3;
        }

        // TODO(crbug.com/40101963): Use WebChromeClient.FileChooserParams.PERMISSION_MODE_* when
        // available.
        @IntDef({PermissionMode.READ, PermissionMode.READ_WRITE})
        @Retention(RetentionPolicy.SOURCE)
        private @interface PermissionMode {
            int READ = 0;
            int READ_WRITE = 1;
        }

        static {
            // It takes less code to loop over an array than to call put() N times.
            String[] tuples =
                    new String[] {
                        "application/*",
                        "application/*",
                        "audio/*",
                        "audio/*",
                        "font/*",
                        "font/*",
                        "image/*",
                        "image/*",
                        "text/*",
                        "text/*",
                        "video/*",
                        "video/*",
                        ".aac",
                        "audio/aac",
                        ".abw",
                        "application/x-abiword",
                        ".arc",
                        "application/x-freearc",
                        ".avif",
                        "image/avif",
                        ".avi",
                        "video/x-msvideo",
                        ".azw",
                        "application/vnd.amazon.ebook",
                        ".bin",
                        "application/octet-stream",
                        ".bmp",
                        "image/bmp",
                        ".bz",
                        "application/x-bzip",
                        ".bz2",
                        "application/x-bzip2",
                        ".cda",
                        "application/x-cdf",
                        ".csh",
                        "application/x-csh",
                        ".css",
                        "text/css",
                        ".csv",
                        "text/csv",
                        ".doc",
                        "application/msword",
                        ".docx",
                        "application/vnd.openxmlformats-officedocument.wordprocessingml.document",
                        ".eot",
                        "application/vnd.ms-fontobject",
                        ".epub",
                        "application/epub+zip",
                        ".gz",
                        "application/gzip",
                        ".gif",
                        "image/gif",
                        ".htm",
                        "text/html",
                        ".html",
                        "text/html",
                        ".ico",
                        "image/vnd.microsoft.icon",
                        ".ics",
                        "text/calendar",
                        ".jar",
                        "application/java-archive",
                        ".jpeg",
                        "image/jpeg",
                        ".jpg",
                        "image/jpeg",
                        ".js",
                        "text/javascript",
                        ".json",
                        "application/json",
                        ".jsonld",
                        "application/ld+json",
                        ".mid",
                        "audio/midi",
                        ".midi",
                        "audio/midi",
                        ".mjs",
                        "text/javascript",
                        ".mp3",
                        "audio/mpeg",
                        ".mp4",
                        "video/mp4",
                        ".mpeg",
                        "video/mpeg",
                        ".mpkg",
                        "application/vnd.apple.installer+xml",
                        ".odp",
                        "application/vnd.oasis.opendocument.presentation",
                        ".ods",
                        "application/vnd.oasis.opendocument.spreadsheet",
                        ".odt",
                        "application/vnd.oasis.opendocument.text",
                        ".oga",
                        "audio/ogg",
                        ".ogv",
                        "video/ogg",
                        ".ogx",
                        "application/ogg",
                        ".opus",
                        "audio/opus",
                        ".otf",
                        "font/otf",
                        ".png",
                        "image/png",
                        ".pdf",
                        "application/pdf",
                        ".php",
                        "application/x-httpd-php",
                        ".ppt",
                        "application/vnd.ms-powerpoint",
                        ".pptx",
                        "application/vnd.openxmlformats-officedocument.presentationml.presentation",
                        ".rar",
                        "application/vnd.rar",
                        ".rtf",
                        "application/rtf",
                        ".sh",
                        "application/x-sh",
                        ".svg",
                        "image/svg+xml",
                        ".swf",
                        "application/x-shockwave-flash",
                        ".tar",
                        "application/x-tar",
                        ".tif",
                        "image/tiff",
                        ".tiff",
                        "image/tiff",
                        ".ts",
                        "video/mp2t",
                        ".ttf",
                        "font/ttf",
                        ".txt",
                        "text/plain",
                        ".vsd",
                        "application/vnd.visio",
                        ".wav",
                        "audio/wav",
                        ".weba",
                        "audio/webm",
                        ".webm",
                        "video/webm",
                        ".webp",
                        "image/webp",
                        ".woff",
                        "font/woff",
                        ".woff2",
                        "font/woff2",
                        ".xhtml",
                        "application/xhtml+xml",
                        ".xls",
                        "application/vnd.ms-excel",
                        ".xlsx",
                        "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet",
                        ".xml",
                        "application/xml",
                        ".xul",
                        "application/vnd.mozilla.xul+xml",
                        ".zip",
                        "application/zip",
                        ".3gp",
                        "video/3gpp",
                        ".3g2",
                        "video/3gpp2",
                        ".7z",
                        "application/x-7z-compressed",
                    };
            Map<String, String> map = new HashMap<String, String>(tuples.length / 2);
            for (int i = 0; i < tuples.length; i += 2) {
                map.put(tuples[i], tuples[i + 1]);
            }
            sAcceptTypesMapping = map;
        }

        public FileChooserParamsImpl(
                int mode,
                boolean openWritable,
                String acceptTypes,
                String title,
                String defaultFilename,
                boolean capture) {
            mMode = mode;
            mOpenWritable = openWritable;
            mAcceptTypes = acceptTypes;
            mTitle = title;
            mDefaultFilename = defaultFilename;
            mCapture = capture;
        }

        public String getAcceptTypesString() {
            return mAcceptTypes;
        }

        public int getMode() {
            return mMode;
        }

        public String[] getAcceptTypes() {
            if (mAcceptTypes == null) {
                return new String[0];
            }
            return mAcceptTypes.split(",");
        }

        public boolean isCaptureEnabled() {
            return mCapture;
        }

        public CharSequence getTitle() {
            return mTitle;
        }

        public String getFilenameHint() {
            return mDefaultFilename;
        }

        public @PermissionMode int getPermissionMode() {
            return mOpenWritable ? PermissionMode.READ_WRITE : PermissionMode.READ;
        }

        public Intent createIntent() {
            String intentAction = Intent.ACTION_GET_CONTENT;

            if (AwFeatureMap.isEnabled(AwFeatures.WEBVIEW_FILE_SYSTEM_ACCESS)) {
                // OPEN_DOCUMENT_TREE must not have any extras or mime type.
                if (mMode == Mode.OPEN_FOLDER) {
                    return new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
                }

                // Use GET_CONTENT (read-only) by default, or CREATE_DOCUMENT for save, and
                // OPEN_DOCUMENT when write is required.
                if (mMode == Mode.SAVE) {
                    intentAction = Intent.ACTION_CREATE_DOCUMENT;
                } else if (mOpenWritable) {
                    intentAction = Intent.ACTION_OPEN_DOCUMENT;
                }
            }

            String mimeType = "*/*";
            Intent i = new Intent(intentAction);
            i.addCategory(Intent.CATEGORY_OPENABLE);
            if (getMode() == WebChromeClient.FileChooserParams.MODE_OPEN_MULTIPLE) {
                i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
            }
            if (mAcceptTypes != null && !mAcceptTypes.trim().isEmpty()) {
                String[] acceptTypesArray = getAcceptTypes();
                if (acceptTypesArray.length > 0) {
                    String[] mimeTypesToAccept = getMimeTypesToAccept(getAcceptTypes());
                    if (mimeTypesToAccept.length > 0) {
                        if (!mimeTypesToAccept[0].trim().isEmpty()) {
                            mimeType = mimeTypesToAccept[0];
                        }
                        i.putExtra(Intent.EXTRA_MIME_TYPES, mimeTypesToAccept);
                    }
                }
            }
            i.setType(mimeType);
            return i;
        }

        /**
         * This method takes a list of types to accept, which could be file extensions, MIME types,
         * or a sub-category of MIME types such as image/*, video/*, etc., and returns a list of
         * MIME types.
         *
         * @return An array of MIME types to accept in the file selector
         */
        private String[] getMimeTypesToAccept(String[] acceptTypesList) {
            ArrayList<String> acceptTypesArray = new ArrayList<String>();
            for (int i = 0; i < acceptTypesList.length; i++) {
                if (sAcceptTypesMapping.containsKey(acceptTypesList[i])) {
                    acceptTypesArray.add(sAcceptTypesMapping.get(acceptTypesList[i]));
                } else if (sAcceptTypesMapping.containsValue(acceptTypesList[i])) {
                    // can also directly use the MIME type in the accept HTML field
                    acceptTypesArray.add(acceptTypesList[i]);
                }
            }
            return acceptTypesArray.toArray(new String[acceptTypesArray.size()]);
        }
    }

    public abstract void showFileChooser(
            Callback<String[]> uploadFilePathsCallback, FileChooserParamsImpl fileChooserParams);

    public abstract void onGeolocationPermissionsShowPrompt(
            String origin, AwGeolocationPermissions.Callback callback);

    public abstract void onGeolocationPermissionsHidePrompt();

    public abstract void onPermissionRequest(AwPermissionRequest awPermissionRequest);

    public abstract void onPermissionRequestCanceled(AwPermissionRequest awPermissionRequest);

    public abstract void onScaleChangedScaled(float oldScale, float newScale);

    protected abstract void handleJsAlert(String url, String message, JsResultReceiver receiver);

    protected abstract void handleJsBeforeUnload(
            String url, String message, JsResultReceiver receiver);

    protected abstract void handleJsConfirm(String url, String message, JsResultReceiver receiver);

    protected abstract void handleJsPrompt(
            String url, String message, String defaultValue, JsPromptResultReceiver receiver);

    protected abstract boolean onCreateWindow(boolean isDialog, boolean isUserGesture);

    protected abstract void onCloseWindow();

    public abstract void onReceivedTouchIconUrl(String url, boolean precomposed);

    public abstract void onReceivedIcon(Bitmap bitmap);

    public abstract void onReceivedTitle(String title);

    protected abstract void onRequestFocus();

    protected abstract View getVideoLoadingProgressView();

    public abstract void onPageStarted(String url);

    public abstract void onPageFinished(String url);

    public abstract void onPageCommitVisible(String url);

    public abstract void onReceivedError(AwWebResourceRequest request, AwWebResourceError error);

    protected abstract void onSafeBrowsingHit(
            AwWebResourceRequest request,
            int threatType,
            Callback<AwSafeBrowsingResponse> callback);

    public abstract void onReceivedHttpError(
            AwWebResourceRequest request, WebResourceResponseInfo response);

    public abstract void onShowCustomView(View view, CustomViewCallback callback);

    public abstract void onHideCustomView();

    public abstract Bitmap getDefaultVideoPoster();

    // --------------------------------------------------------------------------------------------
    //                              Other WebView-specific methods
    // --------------------------------------------------------------------------------------------
    //
    public abstract void onFindResultReceived(
            int activeMatchOrdinal, int numberOfMatches, boolean isDoneCounting);

    /**
     * Called whenever there is a new content picture available.
     *
     * @param picture New picture.
     */
    public abstract void onNewPicture(Picture picture);

    public final void updateTitle(String title, boolean forceNotification) {
        if (!forceNotification && TextUtils.equals(mTitle, title)) return;
        mTitle = title;
        mCallbackHelper.postOnReceivedTitle(mTitle);
    }

    public abstract void onRendererUnresponsive(AwRenderProcess renderProcess);

    public abstract void onRendererResponsive(AwRenderProcess renderProcess);

    public abstract boolean onRenderProcessGone(AwRenderProcessGoneDetail detail);

    public abstract void onReceivedThemeColor(Color color);

    public abstract void onViewportFitChanged(@ViewportFit.EnumType int viewport);

    /** Returns whether the embedder supports screen orientation lock callbacks for this WebView. */
    public boolean isScreenOrientationLockSupported() {
        return false;
    }

    /**
     * Called when web content requests a screen orientation lock while in fullscreen mode.
     *
     * @param requestedOrientation One of the {@link ScreenOrientationLockType} values.
     * @return {@code true} if the embedder accepted and applied the orientation lock.
     */
    public boolean onRequestScreenOrientationLock(
            @ScreenOrientationLockType.EnumType int requestedOrientation) {
        return false;
    }

    /** Called when web content releases an active screen orientation lock. */
    public void onRequestScreenOrientationUnlock() {}
}
