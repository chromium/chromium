// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import android.content.Intent;
import android.net.Uri;
import android.text.TextUtils;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/** Helpers for creating external view intents for downloaded files. */
@NullMarked
public final class DownloadIntentUtils {
    private DownloadIntentUtils() {}

    /**
     * Creates an Intent to open the file in another app by firing an Intent to Android.
     *
     * @param fileUri Uri pointing to the file.
     * @param mimeType MIME type for the file.
     * @param originalUrl The original url of the downloaded file.
     * @param referrer Referrer of the downloaded file.
     * @return Intent that can be used to start an Activity for the file.
     */
    public static Intent createViewIntentForUri(
            @Nullable Uri fileUri,
            @Nullable String mimeType,
            @Nullable String originalUrl,
            @Nullable String referrer) {
        Intent fileIntent = new Intent(Intent.ACTION_VIEW);
        String normalizedMimeType = Intent.normalizeMimeType(mimeType);
        if (TextUtils.isEmpty(normalizedMimeType)) {
            fileIntent.setData(fileUri);
        } else {
            fileIntent.setDataAndType(fileUri, normalizedMimeType);
        }
        fileIntent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        fileIntent.addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        fileIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        setOriginalUrlAndReferralExtraToIntent(fileIntent, originalUrl, referrer);
        return fileIntent;
    }

    /**
     * Adds the originating Uri and referrer extras to an intent if they are not null.
     *
     * @param intent Intent for adding extras.
     * @param originalUrl The original url of the downloaded file.
     * @param referrer Referrer of the downloaded file.
     */
    private static void setOriginalUrlAndReferralExtraToIntent(
            Intent intent, @Nullable String originalUrl, @Nullable String referrer) {
        if (originalUrl != null) {
            intent.putExtra(Intent.EXTRA_ORIGINATING_URI, Uri.parse(originalUrl));
        }
        if (referrer != null) intent.putExtra(Intent.EXTRA_REFERRER, Uri.parse(referrer));
    }
}
