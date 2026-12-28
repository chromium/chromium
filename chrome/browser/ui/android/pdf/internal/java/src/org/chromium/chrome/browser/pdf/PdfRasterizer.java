// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.pdf;

import android.graphics.Canvas;

import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.io.IOException;
import java.io.OutputStream;

/**
 * Support helpers for rasterizing PDF pages inside AndroidX PDF's sandboxed document service into a
 * new {@link android.graphics.pdf.PdfDocument}.
 *
 * <p>Provides {@link OutputPdfDocument} / {@link AndroidOutputPdfDocument} to wrap {@link
 * android.graphics.pdf.PdfDocument} for testability.
 */
@NullMarked
final class PdfRasterizer {
    private PdfRasterizer() {}

    /**
     * Test seam around {@link android.graphics.pdf.PdfDocument}.
     *
     * <p>Robolectric has no shadow for {@link android.graphics.pdf.PdfDocument} (its constructor
     * calls unshadowed native JNI, causing {@code startPage} to fail as closed), and {@link
     * android.graphics.pdf.PdfDocument.Page} is {@code final} with a private constructor so it
     * cannot be mocked or constructed directly in unit tests.
     */
    @VisibleForTesting
    interface OutputPdfDocument extends AutoCloseable {
        Canvas startPage(int width, int height, int pageNumber);

        void finishPage();

        void writeTo(OutputStream out) throws IOException;

        @Override
        void close();
    }

    @VisibleForTesting
    static final class AndroidOutputPdfDocument implements OutputPdfDocument {
        private final android.graphics.pdf.PdfDocument mDocument =
                new android.graphics.pdf.PdfDocument();
        private android.graphics.pdf.PdfDocument.@Nullable Page mCurrentPage;

        @Override
        public Canvas startPage(int width, int height, int pageNumber) {
            android.graphics.pdf.PdfDocument.PageInfo pageInfo =
                    new android.graphics.pdf.PdfDocument.PageInfo.Builder(width, height, pageNumber)
                            .create();
            mCurrentPage = mDocument.startPage(pageInfo);
            return mCurrentPage.getCanvas();
        }

        @Override
        public void finishPage() {
            if (mCurrentPage != null) {
                mDocument.finishPage(mCurrentPage);
                mCurrentPage = null;
            }
        }

        @Override
        public void writeTo(OutputStream out) throws IOException {
            mDocument.writeTo(out);
        }

        @Override
        public void close() {
            mDocument.close();
        }
    }
}
