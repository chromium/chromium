// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import android.content.Intent;
import android.content.pm.ResolveInfo;
import android.net.Uri;
import android.text.TextUtils;
import android.webkit.MimeTypeMap;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;

import org.chromium.base.ContextUtils;
import org.chromium.base.PackageManagerUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.io.File;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;

/** Utility class for MIME type related operations. */
@NullMarked
public class MimeUtils {
    private static final String UNKNOWN_MIME_TYPE = "application/unknown";

    // Mime types that Android can't handle when tries to open the file. Chrome may deduct a better
    // mime type based on file extension.
    private static final HashSet<String> GENERIC_MIME_TYPES =
            new HashSet<>(
                    Arrays.asList(
                            "text/plain",
                            "application/octet-stream",
                            "binary/octet-stream",
                            "binary/data",
                            "octet/stream",
                            "application/download",
                            "application/force-download",
                            "application/unknown"));

    // Set will be more expensive to initialize, so use an ArrayList here.
    private static final List<String> MIME_TYPES_TO_OPEN =
            new ArrayList<>(
                    Arrays.asList(
                            "application/pdf",
                            "application/x-x509-ca-cert",
                            "application/x-x509-user-cert",
                            "application/x-x509-server-cert",
                            "application/x-pkcs12",
                            "application/application/x-pem-file",
                            "application/pkix-cert",
                            "application/x-wifi-config"));

    /**
     * If the given MIME type is null/empty, or one of the "generic" types (such as text/plain or
     * application/octet-stream), map it to a type that Android can deal with. If the given type is
     * not generic, return it normalized (lowercased and trimmed with parameters stripped).
     *
     * @param mimeType MIME type provided by the server.
     * @param url URL of the data being loaded.
     * @param filename file name obtained from content disposition header
     * @return The MIME type that should be used for this data.
     */
    @CalledByNative
    public static @JniType("std::string") String remapGenericMimeType(
            @JniType("std::string") @Nullable String mimeType,
            @JniType("std::string") @Nullable String url,
            @JniType("std::string") String filename) {
        String normalizedMimeType = normalizeMimeType(mimeType);
        if (normalizedMimeType == null || normalizedMimeType.isEmpty()) {
            normalizedMimeType = UNKNOWN_MIME_TYPE;
        }
        if (GENERIC_MIME_TYPES.contains(normalizedMimeType)) {
            String extension = getFileExtension(url, filename);
            String newMimeType =
                    MimeTypeMap.getSingleton()
                            .getMimeTypeFromExtension(extension.toLowerCase(Locale.ROOT));
            if (newMimeType != null) {
                normalizedMimeType = newMimeType;
            }
        }
        return normalizedMimeType;
    }

    /**
     * Retrieve the file extension from a given file name or url.
     *
     * @param url URL to extract the extension.
     * @param filename File name to extract the extension.
     * @return If extension can be extracted from file name, use that. Or otherwise, use the
     *     extension extracted from the url.
     */
    static String getFileExtension(@Nullable String url, String filename) {
        if (!TextUtils.isEmpty(filename)) {
            int index = filename.lastIndexOf(".");
            if (index > 0) return filename.substring(index + 1);
        }
        return MimeTypeMap.getFileExtensionFromUrl(url);
    }

    /**
     * Helper method to find apps that can open PDF file.
     *
     * @return A list of ResolveInfo that can open the PDF type.
     */
    public static List<ResolveInfo> getPdfIntentHandlers() {
        Intent intent = new Intent(Intent.ACTION_VIEW);

        intent.setDataAndType(Uri.fromFile(new File("/empty.pdf")), "application/pdf");
        return PackageManagerUtils.queryIntentActivities(intent, 0);
    }

    /**
     * Helper method to get the app name for the first pdf viewer returned by
     * queryIntentActivities().
     *
     * @return App name.
     */
    public static @Nullable String getDefaultPdfViewerName() {
        List<ResolveInfo> resolveInfos = getPdfIntentHandlers();
        if (resolveInfos.size() > 0) {
            return resolveInfos
                    .get(0)
                    .loadLabel(ContextUtils.getApplicationContext().getPackageManager())
                    .toString();
        }
        return null;
    }

    /**
     * Determines if the download should be immediately opened after downloading.
     *
     * @param mimeType The mime type of the download (normalized before matching).
     * @return true if the downloaded content should be opened, or false otherwise.
     */
    @CalledByNative
    public static boolean canAutoOpenMimeType(@JniType("std::string") @Nullable String mimeType) {
        String normalizedMimeType = normalizeMimeType(mimeType);
        return normalizedMimeType != null && MIME_TYPES_TO_OPEN.contains(normalizedMimeType);
    }

    /**
     * Returns true if {@code mimeType} is one of the generic MIME types that Android cannot
     * dispatch reliably without inspecting the file extension.
     */
    @CalledByNative
    public static boolean isGenericMimeType(@JniType("std::string") @Nullable String mimeType) {
        String normalizedMimeType = normalizeMimeType(mimeType);
        return normalizedMimeType != null && GENERIC_MIME_TYPES.contains(normalizedMimeType);
    }

    /**
     * Returns the file extension mapped by Android's {@link MimeTypeMap} for {@code mimeType}, or
     * an empty string if none exists.
     */
    @CalledByNative
    public static @JniType("std::string") String getPlatformExtensionForMimeType(
            @JniType("std::string") @Nullable String mimeType) {
        String normalizedMimeType = normalizeMimeType(mimeType);
        if (normalizedMimeType == null || normalizedMimeType.isEmpty()) {
            return "";
        }
        String extension = MimeTypeMap.getSingleton().getExtensionFromMimeType(normalizedMimeType);
        return extension != null ? extension : "";
    }

    private static @Nullable String normalizeMimeType(@Nullable String mimeType) {
        // Intent.normalizeMimeType() trims before stripping `;...` parameters, leaving trailing
        // whitespace when parameters follow a space (e.g. "text/plain ; charset=utf-8").
        String normalizedMimeType = Intent.normalizeMimeType(mimeType);
        return normalizedMimeType == null ? null : normalizedMimeType.trim();
    }
}
