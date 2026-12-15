// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.base;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.ClipboardManager;
import android.content.ContentResolver;
import android.content.Context;
import android.content.res.AssetFileDescriptor;
import android.graphics.Bitmap;
import android.graphics.ImageDecoder;
import android.net.Uri;
import android.os.Build;
import android.os.PersistableBundle;
import android.os.TransactionTooLargeException;
import android.text.Html;
import android.text.Spanned;
import android.text.TextUtils;
import android.text.style.CharacterStyle;
import android.text.style.ParagraphStyle;
import android.text.style.UpdateAppearance;
import android.view.textclassifier.TextClassifier;
import android.view.textclassifier.TextLinks;

import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.base.ContentUriOwner;
import org.chromium.base.ContentUriUtils;
import org.chromium.base.ContextUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.StreamUtil;
import org.chromium.base.StrictModeContext;
import org.chromium.base.ThreadUtils;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.task.AsyncTask;
import org.chromium.build.annotations.NullUnmarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.url_formatter.UrlFormatter;
import org.chromium.ui.R;
import org.chromium.ui.base.Clipboard.ClipboardUriMetadata;
import org.chromium.ui.widget.Toast;
import org.chromium.url.GURL;

import java.io.ByteArrayOutputStream;
import java.io.FileInputStream;
import java.io.IOException;
import java.util.ArrayList;
import java.util.Iterator;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Objects;

/** Simple proxy that provides C++ code with an access pathway to the Android clipboard. */
@JNINamespace("ui")
@NullUnmarked // Hard to annotate due to broad catch handlers.
public class ClipboardImpl extends Clipboard
        implements ClipboardManager.OnPrimaryClipChangedListener {
    private static final float CONFIDENCE_THRESHOLD_FOR_URL_DETECTION = 0.99f;

    private static final long MAX_ALLOWED_PNG_SIZE_BYTES = (long) 100e6; // 100 MB.

    // This mime type annotates that clipboard contains a URL.
    private static final String URL_MIME_TYPE = "text/x-moz-url";

    // This mime type annotates that clipboard contains a list of URLs, one per line.
    private static final String URI_LIST_MIME_TYPE = "text/uri-list";

    // Label used for multi-URL clips written by {@link #copyUrlsToClipboard(List)}.
    private static final String URLS_CLIP_LABEL = "urls";

    // This mime type annotates that clipboard contains a text.
    private static final String TEXT_MIME_TYPE = "text/*";

    // This mime type annotates that clipboard contains a plain text.
    private static final String PLAIN_TEXT_MIME_TYPE = "text/plain";

    // This mime type annotates that clipboard contains a PNG image.
    private static final String PNG_MIME_TYPE = "image/png";

    // LINT.IfChange(kMimeTypeDataTransferCustomData)
    public static final String CHROME_WEB_CUSTOM_DATA_MIME_TYPE = "chromium/x-web-custom-data";
    // LINT.ThenChange(/ui/base/clipboard/clipboard_constants.h:kMimeTypeDataTransferCustomData)

    private static @Nullable Boolean sSkipImageMimeTypeCheckForTesting;

    // Necessary for coercing clipboard contents to text if they require
    // access to network resources, etceteras (e.g., URI in clipboard)
    private final Context mContext;

    private ClipboardManager mClipboardManager;

    private @Nullable ImageFileProvider mImageFileProvider;

    private @Nullable ClipboardUriMetadata mPendingCopiedImageMetadata;

    // Timestamp of the primary clip most recently observed by native (either already present when
    // native attached or already forwarded via onPrimaryClipChanged), used to ignore delayed
    // duplicate onPrimaryClipChanged broadcasts (e.g., Android 12+ TextClassifier updates).
    private long mLastObservedClipTimestamp;

    public ClipboardImpl(ClipboardManager clipboardManager) {
        mContext = ContextUtils.getApplicationContext();
        mClipboardManager = clipboardManager;
        mClipboardManager.addPrimaryClipChangedListener(this);
    }

    @Override
    void setNativePtr(long nativeClipboard) {
        super.setNativePtr(nativeClipboard);
        if (nativeClipboard != 0) {
            ClipDescription clipDescription = getPrimaryClipDescriptionNoException();
            mLastObservedClipTimestamp =
                    clipDescription != null && clipDescription.getTimestamp() > 0
                            ? clipDescription.getTimestamp()
                            : 0;
        } else {
            mLastObservedClipTimestamp = 0;
        }
    }

    @Override
    public @Nullable String getCoercedText() {
        if (!hasCoercedText()) return null;

        // getPrimaryClip() has been observed to throw unexpected exceptions for some devices (see
        // crbug.com/654802 and b/31501780)
        try {
            ClipData.Item item = mClipboardManager.getPrimaryClip().getItemAt(0);

            // Reject non-URIs or URIs that point to this app when pasting as text. This prevents
            // malicious apps from using us to read our own private files via coerceToText().
            if (UiAndroidFeatureMap.isEnabled(
                    UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_TEXT)) {
                Uri uri = item.getUri();
                if (item.getText() == null && uri != null && !isTextUriSafeForRead(uri)) {
                    return null;
                }
            }

            return item.coerceToText(mContext).toString();
        } catch (Exception e) {
            return null;
        }
    }

    @Override
    protected boolean hasCoercedText() {
        ClipDescription description = getPrimaryClipDescriptionNoException();
        if (description == null) return false;

        return description.hasMimeType(ClipDescription.MIMETYPE_TEXT_PLAIN)
                || description.hasMimeType(ClipDescription.MIMETYPE_TEXT_HTML)
                || description.hasMimeType(URL_MIME_TYPE);
    }

    private boolean hasStyleSpan(Spanned spanned) {
        Class<?>[] styleClasses = {
            CharacterStyle.class, ParagraphStyle.class, UpdateAppearance.class
        };
        for (Class<?> clazz : styleClasses) {
            if (spanned.nextSpanTransition(-1, spanned.length(), clazz) < spanned.length()) {
                return true;
            }
        }
        return false;
    }

    @Override
    public @Nullable String clipDataToHtmlText(@Nullable ClipData clipData) {
        ClipDescription description = clipData.getDescription();
        if (description.hasMimeType(ClipDescription.MIMETYPE_TEXT_HTML)) {
            String html = clipData.getItemAt(0).getHtmlText();
            if (!TextUtils.isEmpty(html)) {
                return html;
            }
            Uri uri = clipData.getItemAt(0).getUri();
            if (uri != null && !ContentUriUtils.isOpenableFile(uri)) {
                if (UiAndroidFeatureMap.isEnabled(
                        UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_TEXT)) {
                    if (!isTextUriSafeForRead(uri)) return null;
                }
                return ContentUriUtils.readTextFromUri(uri, ClipDescription.MIMETYPE_TEXT_HTML);
            }
        }

        if (description.hasMimeType(ClipDescription.MIMETYPE_TEXT_PLAIN)) {
            CharSequence text = clipData.getItemAt(0).getText();
            if (!(text instanceof Spanned)) return null;
            Spanned spanned = (Spanned) text;
            if (hasStyleSpan(spanned)) {
                return Html.toHtml(spanned, Html.TO_HTML_PARAGRAPH_LINES_CONSECUTIVE);
            }
        }
        return null;
    }

    @Override
    protected @Nullable String getHTMLText() {
        // getPrimaryClip() has been observed to throw unexpected exceptions for some devices (see
        // crbug/654802 and b/31501780)
        try {
            ClipData clipData = mClipboardManager.getPrimaryClip();
            return clipDataToHtmlText(clipData);
        } catch (Exception e) {
            return null;
        }
    }

    @Override
    public boolean hasHTMLOrStyledText() {
        ClipDescription description = getPrimaryClipDescriptionNoException();
        if (description == null) return false;

        boolean isPlainType = description.hasMimeType(ClipDescription.MIMETYPE_TEXT_PLAIN);
        return (isPlainType && hasStyledText(description))
                || description.hasMimeType(ClipDescription.MIMETYPE_TEXT_HTML);
    }

    private static boolean isMultiUrlClip(@Nullable ClipDescription description) {
        return description != null
                && description.hasMimeType(URI_LIST_MIME_TYPE)
                && TextUtils.equals(URLS_CLIP_LABEL, description.getLabel());
    }

    @Override
    boolean hasUrl() {
        return hasUrl(getPrimaryClipDescriptionNoException());
    }

    private boolean hasUrl(@Nullable ClipDescription description) {
        if (description == null) return false;
        if (isMultiUrlClip(description)) return true;

        // ClipDescription#getConfidenceScore is only available on Android S+, so before Android S,
        // we will access the clipboard content and valid by URLUtil#isValidUrl.
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            if (description.hasMimeType(URL_MIME_TYPE)) return true;

            // Only use TextClassifier on text mime type.
            // If getClassificationStatus() is not CLASSIFICATION_COMPLETE,
            // ClipDescription#getConfidenceScore will trows exception.
            if (!description.hasMimeType(TEXT_MIME_TYPE)
                    || !(description.getClassificationStatus()
                            == ClipDescription.CLASSIFICATION_COMPLETE)) {
                return false;
            }

            float score = description.getConfidenceScore(TextClassifier.TYPE_URL);
            return score > CONFIDENCE_THRESHOLD_FOR_URL_DETECTION;
        } else {
            GURL url = new GURL(getCoercedText());
            return url.isValid();
        }
    }

    @Override
    @Nullable String getUrl() {
        ClipDescription clipDescription = getPrimaryClipDescriptionNoException();
        if (!hasUrl(clipDescription)) return null;

        if (isMultiUrlClip(clipDescription)) {
            String text = getCoercedText();
            if (text == null) return null;
            int newline = text.indexOf('\n');
            String firstUrl = newline >= 0 ? text.substring(0, newline) : text;
            return firstUrl.isEmpty() ? null : firstUrl;
        }

        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S) return getCoercedText();

        try {
            ClipData clipData = mClipboardManager.getPrimaryClip();
            ClipDescription description = clipData.getDescription();
            CharSequence firstLinkText = null;
            if (description.hasMimeType(URL_MIME_TYPE)) {
                firstLinkText = getCoercedText();
            } else {
                ClipData.Item item = clipData.getItemAt(0);
                TextLinks textLinks = item.getTextLinks();
                if (textLinks == null || textLinks.getLinks().isEmpty()) return null;

                CharSequence fullText = item.getText();
                Iterator<TextLinks.TextLink> it = textLinks.getLinks().iterator();
                while (it.hasNext()) {
                    TextLinks.TextLink textLink = it.next();
                    if (textLink.getConfidenceScore(TextClassifier.TYPE_URL)
                            > CONFIDENCE_THRESHOLD_FOR_URL_DETECTION) {
                        firstLinkText =
                                fullText.subSequence(textLink.getStart(), textLink.getEnd());
                        break;
                    }
                }
            }
            if (firstLinkText == null) return null;

            // Fixing the URL here since Android thought the string is a URL, but GURL may not
            // recognize the string as a URL. Ex. www.foo.com. Android thinks this is a URL, but
            // GURL doesn't since there is no protocol.
            GURL fixedUrl = UrlFormatter.fixupUrl(firstLinkText.toString());
            return fixedUrl.getSpec();
        } catch (Exception e) {
            return null;
        }
    }

    @Override
    public @Nullable Uri getImageUri() {
        // getPrimaryClip() has been observed to throw unexpected exceptions for some devices (see
        // crbug.com/654802).
        try {
            ClipData clipData = mClipboardManager.getPrimaryClip();
            if (clipData == null
                    || clipData.getItemCount() == 0
                    || !hasImageMimeType(clipData.getDescription())) {
                return null;
            }

            return clipData.getItemAt(0).getUri();
        } catch (Exception e) {
            return null;
        }
    }

    @Override
    public @Nullable Uri getImageUriIfSharedByThisApp() {
        if (mImageFileProvider == null) return null;
        return getUriIfSharedByThisApp(
                mImageFileProvider.getLastCopiedImageMetadata(),
                getImageTimestamp(),
                mImageFileProvider::clearLastCopiedImageMetadata);
    }

    private @Nullable Uri getTextUriIfSharedByThisApp() {
        return getUriIfSharedByThisApp(
                ClipboardTextDataProvider.getLastCopiedMetadata(),
                getTextTimestamp(),
                ClipboardTextDataProvider::clearLastCopiedMetadata);
    }

    private @Nullable Uri getUriIfSharedByThisApp(
            @Nullable ClipboardUriMetadata metadata,
            long clipboardTimestamp,
            Runnable onTimestampMismatch) {
        if (metadata == null || metadata.uri == null) return null;
        if (clipboardTimestamp == ClipboardUriMetadata.INVALID_TIMESTAMP) {
            return null;
        }

        if (clipboardTimestamp != metadata.timestamp) {
            // The system clipboard does not contain URI from us.
            onTimestampMismatch.run();
            return null;
        }

        return metadata.uri;
    }

    private long getTextTimestamp() {
        ClipDescription description = getPrimaryClipDescriptionNoException();
        if (description == null
                || (!description.hasMimeType("text/*")
                        && !description.hasMimeType(CHROME_WEB_CUSTOM_DATA_MIME_TYPE))) {
            return ClipboardUriMetadata.INVALID_TIMESTAMP;
        }

        return description.getTimestamp();
    }

    @Override
    protected long getPrimaryClipTimestamp() {
        ClipDescription description = getPrimaryClipDescriptionNoException();
        return description != null
                ? description.getTimestamp()
                : ClipboardUriMetadata.INVALID_TIMESTAMP;
    }

    /**
     * Returns the primary clip description, or null if the clipboard is empty, access is blocked
     * (e.g., unfocused app or OS DLP policy), or reading threw an exception.
     */
    private @Nullable ClipDescription getPrimaryClipDescriptionNoException() {
        try {
            return mClipboardManager.getPrimaryClipDescription();
        } catch (Exception e) {
            return null;
        }
    }

    /**
     * Checks if a content URI is safe to access under the confused deputy defense.
     *
     * @param uri The URI to validate.
     * @param expectedOwnAppUri The URI previously shared by this app for the current clip, or null.
     * @return true if the URI is a content URI and does not represent an untrusted own-app URI.
     */
    private static boolean isUriSafeForRead(Uri uri, @Nullable Uri expectedOwnAppUri) {
        if (!ContentResolver.SCHEME_CONTENT.equals(uri.getScheme())) {
            return false;
        }
        if (uri.equals(expectedOwnAppUri)) {
            return true;
        }
        @ContentUriOwner int owner = ContentUriUtils.resolveContentUriOwner(uri);
        return owner != ContentUriOwner.EXPORTED_FROM_CURRENT_APP
                && owner != ContentUriOwner.NON_EXPORTED_FROM_CURRENT_APP;
    }

    private boolean isTextUriSafeForRead(Uri uri) {
        return isUriSafeForRead(uri, getTextUriIfSharedByThisApp());
    }

    private boolean isImageUriSafeForRead(Uri uri) {
        return isUriSafeForRead(uri, getImageUriIfSharedByThisApp());
    }

    private static boolean isFileUriSafeForRead(Uri uri) {
        return isUriSafeForRead(uri, /* expectedOwnAppUri= */ null);
    }

    @Override
    protected @Nullable String getImageUriString() {
        Uri uri = getImageUri();
        return uri == null ? null : uri.toString();
    }

    @Override
    public byte @Nullable [] getPng() {
        ThreadUtils.assertOnBackgroundThread();

        Uri uri = getImageUri();
        if (uri == null) return null;

        // Only honor URIs originating from this app when they match the exact one recorded during a
        // copy operation. Other apps' URIs are bounded by the OS grant model.
        if (UiAndroidFeatureMap.isEnabled(
                UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_IMAGES)) {
            if (!isImageUriSafeForRead(uri)) return null;
        }

        ContentResolver cr = ContextUtils.getApplicationContext().getContentResolver();
        String mimeType = cr.getType(uri);
        if (!PNG_MIME_TYPE.equalsIgnoreCase(mimeType)) {
            if (!hasImage()) return null;

            // Android system clipboard contains an image, but it is not a PNG.
            // Try reading it as a bitmap and encoding to a PNG.
            Bitmap bitmap = null;
            try {
                // TODO(crbug.com/40811473): This uses the unsafe ImageDecoder class.
                bitmap = decodeBitmap(cr, uri);
                ByteArrayOutputStream baos = new ByteArrayOutputStream();
                // |quality| is ignored since PNG encoding is lossless. See
                // https://developer.android.com/reference/android/graphics/Bitmap.CompressFormat#PNG.
                if (!bitmap.compress(Bitmap.CompressFormat.PNG, /* quality= */ 100, baos)
                        || baos.size() > MAX_ALLOWED_PNG_SIZE_BYTES) {
                    return null;
                }

                // Release the decoded native pixel buffer before toByteArray() copies the PNG.
                bitmap.recycle();
                bitmap = null;
                return baos.toByteArray();
            } catch (Exception | OutOfMemoryError e) {
                return null;
            } finally {
                if (bitmap != null) {
                    bitmap.recycle();
                }
            }
        }

        // The image is a PNG. Read and return the raw bytes.
        FileInputStream fileStream = null;
        try (AssetFileDescriptor afd = cr.openAssetFileDescriptor(uri, "r")) {
            if (afd == null
                    || afd.getLength() > MAX_ALLOWED_PNG_SIZE_BYTES
                    || afd.getLength() == AssetFileDescriptor.UNKNOWN_LENGTH) {
                return null;
            }
            byte[] data = new byte[(int) afd.getLength()];
            fileStream = new FileInputStream(afd.getFileDescriptor());
            fileStream.read(data);
            return data;
        } catch (Exception e) {
            return null;
        } finally {
            StreamUtil.closeQuietly(fileStream);
        }
    }

    private static Bitmap decodeBitmap(ContentResolver cr, Uri uri) throws IOException {
        return ImageDecoder.decodeBitmap(
                ImageDecoder.createSource(cr, uri),
                (decoder, info, source) -> decoder.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE));
    }

    @Override
    public boolean hasImage() {
        ClipDescription description = getPrimaryClipDescriptionNoException();
        return hasImageMimeType(description);
    }

    private static boolean hasImageMimeType(@Nullable ClipDescription description) {
        return (description != null)
                && (description.hasMimeType("image/*")
                        || (sSkipImageMimeTypeCheckForTesting != null
                                && sSkipImageMimeTypeCheckForTesting));
    }

    /** Return the timestamp for the content in the clipboard if the clipboard contains an image. */
    private long getImageTimestamp() {
        ClipDescription description = getPrimaryClipDescriptionNoException();
        if (description == null || !description.hasMimeType("image/*")) {
            return ClipboardUriMetadata.INVALID_TIMESTAMP;
        }

        return description.getTimestamp();
    }

    @Override
    protected String[][] getFilenames() {
        // getPrimaryClip() has been observed to throw unexpected exceptions for some devices (see
        // crbug/654802 and b/31501780)
        List<String[]> uris = new ArrayList<String[]>();
        try {
            ClipData clipData = mClipboardManager.getPrimaryClip();
            for (int i = 0; i < clipData.getItemCount(); i++) {
                Uri uri = clipData.getItemAt(i).getUri();
                if (ContentUriUtils.isOpenableFile(uri)) {
                    // Reject non-URIs or URIs originating from this app to prevent the
                    // browser from opening private files on behalf of an untrusted paste request.
                    if (UiAndroidFeatureMap.isEnabled(
                            UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)) {
                        if (!isFileUriSafeForRead(uri)) continue;
                    }

                    String uriString = uri.toString();
                    String displayName = ContentUriUtils.maybeGetDisplayName(uriString);
                    if (displayName == null) {
                        displayName = new String();
                    }
                    uris.add(new String[] {uriString, displayName});
                }
            }
        } catch (Exception e) {
            // Return an empty list below if there is an error accessing ClipData.
        }
        return uris.toArray(new String[][] {});
    }

    @Override
    public boolean hasFilenames() {
        if (getPrimaryClipDescriptionNoException() == null) return false;

        // getPrimaryClip() has been observed to throw unexpected exceptions for some devices (see
        // crbug/654802 and b/31501780)
        try {
            ClipData clipData = mClipboardManager.getPrimaryClip();
            for (int i = 0; i < clipData.getItemCount(); i++) {
                Uri uri = clipData.getItemAt(i).getUri();
                if (ContentUriUtils.isOpenableFile(uri)) {
                    // Reject non-URIs or URIs originating from this app to prevent the browser from
                    // opening private files on behalf of an untrusted paste request.
                    if (UiAndroidFeatureMap.isEnabled(
                            UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)) {
                        if (!isFileUriSafeForRead(uri)) continue;
                    }
                    return true;
                }
            }
            return false;
        } catch (Exception e) {
            return false;
        }
    }

    @Override
    public void setText(final String text) {
        setText("text", text, false);
    }

    @Override
    public void setText(final String label, final String text) {
        setText(label, text, false);
    }

    @Override
    public void setText(final String label, final String text, boolean notifyOnSuccess) {
        if (setPrimaryClipNoException(ClipData.newPlainText(label, text))) {
            if (notifyOnSuccess) {
                showToastIfNeeded(R.string.copied);
            }
        } else {
            showCopyToClipboardFailureMessage();
        }
    }

    @Override
    void setHTMLText(final String html, final String text) {
        if (!setPrimaryClipNoException(ClipData.newHtmlText("html", text, html))) {
            showCopyToClipboardFailureMessage();
        }
    }

    @Override
    protected boolean setClipboardText(
            @JniType("std::map<std::string, std::string>") Map<String, String> textData) {
        String html = textData.get(ClipDescription.MIMETYPE_TEXT_HTML);
        String text = textData.get(ClipDescription.MIMETYPE_TEXT_PLAIN);
        String webCustomData = textData.get(CHROME_WEB_CUSTOM_DATA_MIME_TYPE);

        if (html != null && TextUtils.isEmpty(text)) {
            text = Html.fromHtml(html, Html.FROM_HTML_MODE_LEGACY).toString();
        }

        ArrayList<String> mimeTypes = new ArrayList<>();
        ClipData.Item item = null;

        if (html != null && text != null) {
            mimeTypes.add(ClipDescription.MIMETYPE_TEXT_HTML);
            mimeTypes.add(ClipDescription.MIMETYPE_TEXT_PLAIN);
            item = new ClipData.Item(text, html);
        } else if (text != null) {
            mimeTypes.add(ClipDescription.MIMETYPE_TEXT_PLAIN);
            item = new ClipData.Item(text);
        }
        if (webCustomData != null) {
            mimeTypes.add(CHROME_WEB_CUSTOM_DATA_MIME_TYPE);
            if (item == null) {
                item = new ClipData.Item("");
            }
        }

        if (item == null) {
            clear();
            return false;
        }

        ClipDescription description = new ClipDescription("data", mimeTypes.toArray(new String[0]));
        if (webCustomData != null) {
            PersistableBundle extras = new PersistableBundle();
            extras.putString(CHROME_WEB_CUSTOM_DATA_MIME_TYPE, webCustomData);
            description.setExtras(extras);
        }

        ClipData clip = new ClipData(description, item);
        if (!setPrimaryClipNoException(clip)) {
            showCopyToClipboardFailureMessage();
            return false;
        }
        return true;
    }

    @Override
    protected boolean hasClipboardDataForMimeType(@JniType("std::string") String mimeType) {
        ClipDescription description = getPrimaryClipDescriptionNoException();
        return description != null && description.hasMimeType(mimeType);
    }

    @Override
    protected @JniType("std::optional<std::string>") @Nullable String getCustomClipData(
            @JniType("std::string") String customMimeType) {
        // getPrimaryClip() can throw, e.g. when the reply exceeds the Binder buffer.
        try {
            ClipData clipData = mClipboardManager.getPrimaryClip();
            if (clipData == null || !clipData.getDescription().hasMimeType(customMimeType)) {
                return null;
            }
            PersistableBundle extras = clipData.getDescription().getExtras();
            if (extras != null && extras.containsKey(customMimeType)) {
                return extras.getString(customMimeType);
            }
            // Oversized custom data is offloaded to a content URI instead of the extras.
            Uri uri = clipData.getItemAt(0).getUri();
            if (uri == null || !isTextUriSafeForRead(uri)) return null;
            return ContentUriUtils.readTextFromUri(uri, customMimeType);
        } catch (Exception e) {
            return null;
        }
    }

    @Override
    public void setPassword(final String password) {
        ClipData clipData = ClipData.newPlainText("password", password);
        PersistableBundle extras = new PersistableBundle();
        extras.putBoolean(ClipDescription.EXTRA_IS_SENSITIVE, true);
        clipData.getDescription().setExtras(extras);
        if (!setPrimaryClipNoException(clipData)) {
            showCopyToClipboardFailureMessage();
        }
    }

    @Override
    public void setImageUri(final Uri uri) {
        setImageUri(uri, false);
    }

    @Override
    public void setImageUri(final Uri uri, boolean notifyOnSuccess) {
        setImageUri(uri, notifyOnSuccess, /* isNativeWrite= */ false);
    }

    private void setImageUri(final Uri uri, boolean notifyOnSuccess, boolean isNativeWrite) {
        if (uri == null) {
            if (isNativeWrite) {
                onNativeImageClipWritten(ClipboardUriMetadata.INVALID_TIMESTAMP);
            }
            showCopyToClipboardFailureMessage();
            return;
        }

        // ClipData.newUri may access the disk (for reading mime types), and cause
        // StrictModeDiskReadViolation if do it on UI thread.
        new AsyncTask<ClipData>() {
            @Override
            protected ClipData doInBackground() {
                return ClipData.newUri(
                        ContextUtils.getApplicationContext().getContentResolver(), "image", uri);
            }

            @Override
            protected void onPostExecute(@Nullable ClipData clipData) {
                setImageUri(uri, clipData, notifyOnSuccess, isNativeWrite);
            }
        }.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
    }

    @Override
    public void setImageUri(Uri uri, ClipData clipData, boolean notifyOnSuccess) {
        setImageUri(uri, clipData, notifyOnSuccess, /* isNativeWrite= */ false);
    }

    private void setImageUri(
            Uri uri, ClipData clipData, boolean notifyOnSuccess, boolean isNativeWrite) {
        boolean clipWritten = setPrimaryClipNoException(clipData);
        if (clipWritten) {
            if (notifyOnSuccess) {
                showToastIfNeeded(R.string.image_copied);
            }
        } else {
            showCopyToClipboardFailureMessage();
        }

        // Storing timestamp is for avoiding accessing the system clipboard data, which may
        // cause the clipboard access notification to show up, when we try to clean up the
        // image file. There is a small chance that the clipboard image is updated between
        // |setPrimaryClipNoException| and |getImageTimestamp|, and we will get a wrong
        // timestamp. That is okay: if the timestamp is wrong here, we just keep the image
        // file (and, for native writes, local-only formats) until the next clipboard change.
        long imageTimestamp = getImageTimestamp();
        if (isNativeWrite) {
            // The image clip lands asynchronously after CommitToAndroidClipboard() finished, so
            // its timestamp is newer than native's recorded write time. Record this clip as
            // native's own so onPrimaryClipChanged() and window focus checks do not mistake it
            // for an external clipboard change, and clear the pending native write flag even if
            // writing failed.
            onNativeImageClipWritten(
                    clipWritten ? imageTimestamp : ClipboardUriMetadata.INVALID_TIMESTAMP);
        }

        if (mImageFileProvider == null) {
            mPendingCopiedImageMetadata = new ClipboardUriMetadata(uri, imageTimestamp);
        } else {
            mImageFileProvider.storeLastCopiedImageMetadata(
                    new ClipboardUriMetadata(uri, imageTimestamp));
        }
    }

    @Override
    public boolean setImage(final byte[] imageData, final String extension) {
        if (mImageFileProvider == null || imageData.length == 0) {
            // Since |mImageFileProvider| is set on very early on during process init, and if
            // setImage is called before the file provider is set, we can just drop it on the floor.
            return false;
        }

        mImageFileProvider.storeImageAndGenerateUri(
                imageData,
                extension,
                (Uri uri) -> {
                    setImageUri(uri, /* notifyOnSuccess= */ false, /* isNativeWrite= */ true);
                });
        return true;
    }

    @Override
    public void setFilenames(final String[] uriList) {
        ClipData clipData = null;
        ContentResolver cr = ContextUtils.getApplicationContext().getContentResolver();
        for (int i = 0; i < uriList.length; i++) {
            Uri uri = null;
            try {
                uri = Uri.parse(uriList[i]);
            } catch (Exception e) {
                // Handle null uri below.
            }
            if (uri == null) {
                continue;
            }
            if (clipData == null) {
                clipData = ClipData.newUri(cr, null, uri);
            } else {
                clipData.addItem(cr, new ClipData.Item(uri));
            }
        }
        if (clipData != null) {
            setPrimaryClipNoException(clipData);
        } else {
            clear();
        }
    }

    @Override
    protected void clear() {
        try {
            mClipboardManager.clearPrimaryClip();
        } catch (Exception e) {
            // Fall back to set an empty string to the clipboard.
            setPrimaryClipNoException(ClipData.newPlainText(null, null));
            return;
        }
    }

    @VisibleForTesting
    boolean setPrimaryClipNoException(@Nullable ClipData clip) {
        // Attempt to set the payload to clipboard directly.
        try {
            setPrimaryClip(clip);
            return true;
        } catch (Exception ex) {
            // If setting inline throws TransactionTooLargeException, fall back to
            // offloading oversized payload to ClipboardTextDataProvider.
            if (ex instanceof RuntimeException
                    && ex.getCause() instanceof TransactionTooLargeException
                    && UiAndroidFeatureMap.isEnabled(
                            UiAndroidFeatures.CLIPBOARD_OVERSIZED_PAYLOAD_PROVIDER)) {
                return setOversizedTextPrimaryClip(clip);
            }
            return false;
        }
    }

    private boolean setOversizedTextPrimaryClip(ClipData clip) {
        ClipData.Item item = clip.getItemAt(0);
        String text = Objects.toString(item.getText(), null);
        String html = item.getHtmlText();
        PersistableBundle extras = clip.getDescription().getExtras();
        String webCustomData =
                extras != null ? extras.getString(CHROME_WEB_CUSTOM_DATA_MIME_TYPE) : null;
        if (extras != null) {
            extras.remove(CHROME_WEB_CUSTOM_DATA_MIME_TYPE);
        }

        // Offload HTML and web custom data to provider URI while keeping text inline.
        if (html != null || webCustomData != null) {
            Uri uri = ClipboardTextDataProvider.store(/* text= */ null, html, webCustomData);
            if (uri != null) {
                try {
                    setPrimaryClip(
                            new ClipData(
                                    clip.getDescription(),
                                    new ClipData.Item(text, null, null, uri)));
                    ClipboardTextDataProvider.storeLastCopiedMetadata(
                            new ClipboardUriMetadata(uri, getTextTimestamp()));
                    return true;
                } catch (Exception ignored) {
                }
            }
        }

        // Offload all payloads to provider URI.
        Uri uri = ClipboardTextDataProvider.store(text, html, webCustomData);
        if (uri != null) {
            try {
                setPrimaryClip(
                        new ClipData(
                                clip.getDescription(), new ClipData.Item(null, null, null, uri)));
                ClipboardTextDataProvider.storeLastCopiedMetadata(
                        new ClipboardUriMetadata(uri, getTextTimestamp()));
                return true;
            } catch (Exception ignored) {
            }
        }
        return false;
    }

    private void setPrimaryClip(@Nullable ClipData clip) {
        final String manufacturer = Build.MANUFACTURER.toLowerCase(Locale.US);
        // See crbug.com/1123727, there are OEM devices having strict mode violations in their
        // Android framework code. Disabling strict mode for non-google devices.
        try (StrictModeContext ignored =
                manufacturer.equals("google") ? null : StrictModeContext.allowAllThreadPolicies()) {
            mClipboardManager.setPrimaryClip(clip);
        }
    }

    private void showCopyToClipboardFailureMessage() {
        String text = mContext.getString(R.string.copy_to_clipboard_failure_message);
        Toast.makeText(mContext, text, Toast.LENGTH_SHORT).show();
    }

    @Override
    public void setImageFileProvider(ImageFileProvider imageFileProvider) {
        mImageFileProvider = imageFileProvider;

        if (mPendingCopiedImageMetadata != null) {
            mImageFileProvider.storeLastCopiedImageMetadata(mPendingCopiedImageMetadata);
            mPendingCopiedImageMetadata = null;
        }
    }

    /**
     * Tells the C++ Clipboard that the clipboard has changed.
     *
     * <p>Implements OnPrimaryClipChangedListener to listen for clipboard updates.
     */
    @Override
    public void onPrimaryClipChanged() {
        RecordUserAction.record("MobileClipboardChanged");
        // Android delivers onPrimaryClipChanged for our own writes as well as for foreign
        // clipboard changes, and may deliver delayed duplicate callbacks with the same clip
        // timestamp (e.g., after Android 12+ text classification). Native writes already bumped
        // the native clipboard sequence number synchronously in CommitToAndroidClipboard and
        // recorded last-modified time (updated in onNativeImageClipWritten for images), and
        // attaching native already observes any pre-existing clip. Bumping the sequence number
        // again for the same clip would signal a false divergence for any listeners that captured
        // it synchronously relative to the write or read, so ignore echoes of already-seen clips.
        // Newer non-native clips clear local-only formats and notify; when the description is
        // unavailable (empty clipboard, unfocused app, or OS DLP), mark native out of date without
        // advancing last-modified time or clearing local-only formats.
        ClipDescription clipDescription = getPrimaryClipDescriptionNoException();
        if (clipDescription == null) {
            notifyPrimaryClipUnavailable(/* clipChanged= */ true);
            return;
        }
        if (clipDescription.getTimestamp() > 0) {
            long clipTimestamp = clipDescription.getTimestamp();
            if (clipTimestamp <= mLastObservedClipTimestamp
                    || clipTimestamp <= getLastModifiedTimeMs()) {
                return;
            }
            mLastObservedClipTimestamp = clipTimestamp;
            clearLocalOnlyFormats();
        }
        notifyPrimaryClipChanged();
    }

    private static ClipData createUrlClipData(GURL url) {
        return new ClipData(
                "url",
                new String[] {URL_MIME_TYPE, PLAIN_TEXT_MIME_TYPE},
                new ClipData.Item(url.getSpec()));
    }

    private void setPrimaryClipWithToast(ClipData clip, @Nullable CharSequence toastText) {
        if (setPrimaryClipNoException(clip)) {
            if (toastText != null) showToastIfNeeded(toastText);
        } else {
            showCopyToClipboardFailureMessage();
        }
    }

    @Override
    public void copyUrlToClipboard(GURL url) {
        setPrimaryClipWithToast(createUrlClipData(url), mContext.getString(R.string.link_copied));
    }

    @Override
    public void copyUrlsToClipboard(
            List<GURL> urls, boolean isSensitive, @Nullable String toastText) {
        assert !urls.isEmpty();
        if (urls.isEmpty()) return;

        ClipData clip;
        if (urls.size() == 1) {
            clip = createUrlClipData(urls.get(0));
        } else {
            // Several URLs are joined into one item because Chrome and many apps read only the
            // first `ClipData` item when they paste text.
            StringBuilder text = new StringBuilder();
            for (GURL url : urls) {
                if (text.length() > 0) text.append('\n');
                text.append(url.getSpec());
            }
            clip =
                    new ClipData(
                            URLS_CLIP_LABEL,
                            new String[] {URI_LIST_MIME_TYPE, PLAIN_TEXT_MIME_TYPE},
                            new ClipData.Item(text.toString()));
        }
        if (isSensitive) markClipSensitive(clip);
        setPrimaryClipWithToast(clip, toastText);
    }

    private static void markClipSensitive(ClipData clip) {
        PersistableBundle extras = new PersistableBundle();
        extras.putBoolean(ClipDescription.EXTRA_IS_SENSITIVE, true);
        clip.getDescription().setExtras(extras);
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        if (!hasFocus) {
            return;
        }
        onPrimaryClipTimestampInvalidated();
    }

    private void onPrimaryClipTimestampInvalidated() {
        ClipDescription clipDescription = getPrimaryClipDescriptionNoException();
        if (clipDescription == null) {
            notifyPrimaryClipUnavailable(/* clipChanged= */ false);
            return;
        }

        long timestamp = clipDescription.getTimestamp();
        if (timestamp > mLastObservedClipTimestamp) {
            mLastObservedClipTimestamp = timestamp;
        }
        if (timestamp > getLastModifiedTimeMs()) {
            clearLocalOnlyFormats();
        }
        notifyPrimaryClipTimestampInvalidated(timestamp);
    }

    @Override
    public long getLastModifiedTimeMs() {
        return getLastModifiedTimeToJavaTime();
    }

    /**
     * Allows the ClipboardManager Android Service to be replaced with a mock for tests, returning
     * the original so that it can be restored.
     */
    public ClipboardManager overrideClipboardManagerForTesting(ClipboardManager manager) {
        ClipboardManager oldManager = mClipboardManager;
        mClipboardManager = manager;
        mLastObservedClipTimestamp = 0;
        return oldManager;
    }

    @Override
    public boolean canPaste() {
        return mClipboardManager.hasPrimaryClip();
    }

    @Override
    public boolean canCopy() {
        return true;
    }

    /**
     * Check Whether the ClipDescription has stypled text.
     *
     * @param description The {@link ClipDescription} to check if it has stytled text.
     * @return True if the system clipboard contain a styled text, otherwise, false.
     */
    private boolean hasStyledText(ClipDescription description) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            return description.isStyledText();
        } else {
            return hasStyledTextOnPreS();
        }
    }

    private boolean hasStyledTextOnPreS() {
        CharSequence text;
        try {
            // getPrimaryClip() has been observed to throw unexpected exceptions for some devices
            // (see crbug.com/654802 and b/31501780)
            text = mClipboardManager.getPrimaryClip().getItemAt(0).getText();
        } catch (Exception e) {
            return false;
        }

        if (text instanceof Spanned) {
            Spanned spanned = (Spanned) text;
            return hasStyleSpan(spanned);
        }

        return false;
    }

    /**
     * Conditionally show a toast to avoid duplicate notifications in Android 13+
     * https://developer.android.com/develop/ui/views/touch-and-input/copy-paste#duplicate-notifications
     */
    private void showToastIfNeeded(@StringRes int stringId) {
        showToastIfNeeded(mContext.getString(stringId));
    }

    private void showToastIfNeeded(CharSequence text) {
        if (Build.VERSION.SDK_INT > Build.VERSION_CODES.S_V2) return;
        Toast.makeText(mContext, text, Toast.LENGTH_SHORT).show();
    }

    public static void setSkipImageMimeTypeCheckForTesting(Boolean doSkip) {
        ResettersForTesting.register(() -> sSkipImageMimeTypeCheckForTesting = null);
        sSkipImageMimeTypeCheckForTesting = doSkip;
    }
}
