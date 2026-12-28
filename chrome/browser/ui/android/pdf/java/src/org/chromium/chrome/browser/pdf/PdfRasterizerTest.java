// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.pdf;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.pdf.PdfRenderer;
import android.os.ParcelFileDescriptor;

import androidx.test.filters.SmallTest;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseJUnit4ClassRunner;
import org.chromium.base.test.util.Batch;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;

/** On-device instrumentation unit tests for {@link PdfRasterizer.AndroidOutputPdfDocument}. */
@RunWith(BaseJUnit4ClassRunner.class)
@Batch(Batch.UNIT_TESTS)
public class PdfRasterizerTest {
    @Rule public TemporaryFolder mTempFolder = new TemporaryFolder();

    @Test
    @SmallTest
    public void testAndroidOutputPdfDocument_writesMultiPagePdfAndCloses() throws Exception {
        ByteArrayOutputStream outputStream = new ByteArrayOutputStream();
        Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG);

        PdfRasterizer.AndroidOutputPdfDocument closedDoc;
        try (PdfRasterizer.AndroidOutputPdfDocument doc =
                new PdfRasterizer.AndroidOutputPdfDocument()) {
            closedDoc = doc;
            drawSolidBitmapPage(
                    doc,
                    /* pageNumber= */ 0,
                    /* width= */ 100,
                    /* height= */ 200,
                    Color.RED,
                    paint);
            drawSolidBitmapPage(
                    doc,
                    /* pageNumber= */ 1,
                    /* width= */ 150,
                    /* height= */ 250,
                    Color.BLUE,
                    paint);
            doc.writeTo(outputStream);
        }
        assertThrows(IllegalStateException.class, () -> closedDoc.startPage(10, 10, 0));

        byte[] pdfBytes = outputStream.toByteArray();
        assertTrue("Expected non-empty PDF output", pdfBytes.length >= 5);
        assertEquals("%PDF-", new String(pdfBytes, 0, 5, StandardCharsets.US_ASCII));

        File pdfFile = mTempFolder.newFile("rasterized.pdf");
        try (FileOutputStream fos = new FileOutputStream(pdfFile)) {
            fos.write(pdfBytes);
        }

        try (ParcelFileDescriptor pfd =
                        ParcelFileDescriptor.open(pdfFile, ParcelFileDescriptor.MODE_READ_ONLY);
                PdfRenderer renderer = new PdfRenderer(pfd)) {
            assertEquals(2, renderer.getPageCount());
            assertRenderedPageDimensionsAndCenterColor(
                    renderer,
                    /* pageIndex= */ 0,
                    /* expectedWidth= */ 100,
                    /* expectedHeight= */ 200,
                    /* expectRed= */ true);
            assertRenderedPageDimensionsAndCenterColor(
                    renderer,
                    /* pageIndex= */ 1,
                    /* expectedWidth= */ 150,
                    /* expectedHeight= */ 250,
                    /* expectRed= */ false);
        }
    }

    @Test
    @SmallTest
    public void testAndroidOutputPdfDocument_finishPageWithoutActivePageIsNoOp() throws Exception {
        ByteArrayOutputStream outputStream = new ByteArrayOutputStream();

        try (PdfRasterizer.AndroidOutputPdfDocument doc =
                new PdfRasterizer.AndroidOutputPdfDocument()) {
            // Calling finishPage() before any page is started should be a safe no-op.
            doc.finishPage();

            Canvas canvas = doc.startPage(/* width= */ 80, /* height= */ 120, /* pageNumber= */ 0);
            canvas.drawColor(Color.GREEN);
            doc.finishPage();
            // Calling finishPage() a second time after finishing the active page should also no-op.
            doc.finishPage();

            doc.writeTo(outputStream);
        }

        byte[] pdfBytes = outputStream.toByteArray();
        assertTrue("Expected non-empty PDF output", pdfBytes.length >= 5);
        assertEquals("%PDF-", new String(pdfBytes, 0, 5, StandardCharsets.US_ASCII));
    }

    private static void drawSolidBitmapPage(
            PdfRasterizer.AndroidOutputPdfDocument doc,
            int pageNumber,
            int width,
            int height,
            int color,
            Paint paint) {
        Bitmap sourceBitmap = Bitmap.createBitmap(width * 2, height * 2, Bitmap.Config.ARGB_8888);
        try {
            sourceBitmap.eraseColor(color);
            Canvas canvas = doc.startPage(width, height, pageNumber);
            try {
                canvas.drawBitmap(sourceBitmap, null, new Rect(0, 0, width, height), paint);
            } finally {
                doc.finishPage();
            }
        } finally {
            sourceBitmap.recycle();
        }
    }

    private static void assertRenderedPageDimensionsAndCenterColor(
            PdfRenderer renderer,
            int pageIndex,
            int expectedWidth,
            int expectedHeight,
            boolean expectRed) {
        try (PdfRenderer.Page page = renderer.openPage(pageIndex)) {
            assertEquals(expectedWidth, page.getWidth());
            assertEquals(expectedHeight, page.getHeight());

            Bitmap rendered =
                    Bitmap.createBitmap(expectedWidth, expectedHeight, Bitmap.Config.ARGB_8888);
            try {
                rendered.eraseColor(Color.WHITE);
                page.render(rendered, null, null, PdfRenderer.Page.RENDER_MODE_FOR_DISPLAY);
                int pixel = rendered.getPixel(expectedWidth / 2, expectedHeight / 2);
                assertEquals(255, Color.alpha(pixel));
                if (expectRed) {
                    assertTrue(
                            "Expected red channel > 240, got " + Color.red(pixel),
                            Color.red(pixel) > 240);
                    assertTrue(
                            "Expected green channel < 15, got " + Color.green(pixel),
                            Color.green(pixel) < 15);
                    assertTrue(
                            "Expected blue channel < 15, got " + Color.blue(pixel),
                            Color.blue(pixel) < 15);
                } else {
                    assertTrue(
                            "Expected blue channel > 240, got " + Color.blue(pixel),
                            Color.blue(pixel) > 240);
                    assertTrue(
                            "Expected red channel < 15, got " + Color.red(pixel),
                            Color.red(pixel) < 15);
                    assertTrue(
                            "Expected green channel < 15, got " + Color.green(pixel),
                            Color.green(pixel) < 15);
                }
            } finally {
                rendered.recycle();
            }
        }
    }
}
