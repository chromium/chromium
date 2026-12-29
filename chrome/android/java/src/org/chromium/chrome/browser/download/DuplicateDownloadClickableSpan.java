// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import android.net.Uri;
import android.text.style.ClickableSpan;
import android.view.View;
import android.webkit.MimeTypeMap;

import org.chromium.base.task.AsyncTask;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.components.download.DownloadCollectionBridge;

import java.io.File;

/**
 * Class for opening a download file when clicking a file name on a duplicate download dialog or
 * infobar.
 */
@NullMarked
public class DuplicateDownloadClickableSpan extends ClickableSpan {
    private final @Nullable Runnable mRunnable;
    private final @Nullable OtrProfileId mOtrProfileId;
    private final String mFilePath;
    private final @DownloadOpenSource int mSource;

    /**
     * Constructor.
     *
     * @param filePath file path of the download files.
     * @param runnable Runnable that will be executed when clicking the file name.
     * @param otrProfileId Off the record profile ID.
     * @param source Enum for UMA reporting.
     */
    public DuplicateDownloadClickableSpan(
            String filePath,
            Runnable runnable,
            @Nullable OtrProfileId otrProfileId,
            @DownloadOpenSource int source) {
        mRunnable = runnable;
        mOtrProfileId = otrProfileId;
        mFilePath = filePath;
        mSource = source;
    }

    private class ClickableSpanAsyncTask extends AsyncTask<@Nullable String> {
        private @Nullable String mMimeType;
        private @Nullable String mFileName;

        @Override
        protected @Nullable String doInBackground() {
            File file = new File(mFilePath);
            if (DownloadCollectionBridge.shouldPublishDownload(mFilePath)) {
                mFileName = file.getName();
                Uri uri = DownloadCollectionBridge.getDownloadUriForFileName(mFileName);
                mMimeType = getMimeTypeFromUri(Uri.fromFile(file));
                return uri == null ? null : uri.toString();
            } else {
                if (file.exists()) return mFilePath;
                return null;
            }
        }

        @Override
        protected void onPostExecute(@Nullable String filePath) {
            if (mRunnable != null) mRunnable.run();
            if (filePath != null) {
                DownloadUtils.openDownload(
                        filePath, mMimeType, null, mOtrProfileId, null, null, mSource, mFileName);
            } else {
                DownloadManagerService.openDownloadsPage(mOtrProfileId, mSource);
            }
        }
    }

    @Override
    public void onClick(View view) {
        new ClickableSpanAsyncTask().executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
    }

    /**
     * Retrieve the mime type based on the given file URI.
     *
     * @param fileUri URI of the file
     * @return Possible mime type of the file.
     */
    private static @Nullable String getMimeTypeFromUri(Uri fileUri) {
        String extension = MimeTypeMap.getFileExtensionFromUrl(fileUri.toString());
        return MimeTypeMap.getSingleton().getMimeTypeFromExtension(extension);
    }
}
