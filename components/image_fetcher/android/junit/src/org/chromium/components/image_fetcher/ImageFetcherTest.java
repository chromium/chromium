// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.image_fetcher;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.verify;

import static org.chromium.net.NetworkTrafficAnnotationTag.TRAFFIC_ANNOTATION_FOR_TESTS;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ImageDecoder;
import android.graphics.Paint;
import android.graphics.Rect;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.GraphicsMode;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.net.NetworkTrafficAnnotationTag;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;

/** Test for ImageFetcher.java. */
@RunWith(BaseRobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class ImageFetcherTest {
    private static final GURL URL = JUnitTestGURLs.EXAMPLE_URL;
    private static final GURL URL_2 = JUnitTestGURLs.URL_2;
    private static final String CLIENT_NAME = "client";
    private static final int WIDTH_PX = 100;
    private static final int HEIGHT_PX = 200;
    private static final int EXPIRATION_INTERVAL = 60;

    /** Concrete implementation for testing purposes. */
    private static class ImageFetcherForTest extends ImageFetcher {
        ImageFetcherForTest(ImageFetcherBridge imageFetcherBridge) {
            super(imageFetcherBridge);
        }

        @Override
        public void fetchGif(final Params params, Callback<ImageDataFetchResult> callback) {}

        @Override
        public void fetchImage(final Params params, Callback<Bitmap> callback) {}

        @Override
        public void fetchImageWithRequestMetadata(
                final Params params, Callback<ImageFetchResult> callback) {}

        @Override
        public void clear() {}

        @Override
        public int getConfig() {
            return 0;
        }

        @Override
        public void destroy() {}
    }

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock ImageFetcherBridge mBridge;

    private final Bitmap mBitmap =
            Bitmap.createBitmap(WIDTH_PX, HEIGHT_PX, Bitmap.Config.ARGB_8888);

    private ImageFetcherForTest mImageFetcher;

    @Before
    public void setUp() {
        mImageFetcher = Mockito.spy(new ImageFetcherForTest(mBridge));
    }

    @Test
    public void testParamsAnnotationEquality() {
        NetworkTrafficAnnotationTag first = Mockito.mock(NetworkTrafficAnnotationTag.class);
        NetworkTrafficAnnotationTag same = Mockito.mock(NetworkTrafficAnnotationTag.class);
        NetworkTrafficAnnotationTag different = Mockito.mock(NetworkTrafficAnnotationTag.class);
        Mockito.when(first.getHashCode()).thenReturn(123);
        Mockito.when(same.getHashCode()).thenReturn(123);
        Mockito.when(different.getHashCode()).thenReturn(456);
        ImageFetcher.Params params = ImageFetcher.Params.create(URL, CLIENT_NAME, first);
        ImageFetcher.Params equivalent = ImageFetcher.Params.create(URL, CLIENT_NAME, same);
        assertEquals(params, equivalent);
        assertEquals(params.hashCode(), equivalent.hashCode());
        assertNotEquals(params, ImageFetcher.Params.create(URL, CLIENT_NAME, different));
    }

    @Test
    public void testLegacyParams() {
        ImageFetcher.Params params =
                ImageFetcher.Params.create(URL.getSpec(), CLIENT_NAME, WIDTH_PX, HEIGHT_PX);
        assertNull(params.trafficAnnotation);
        assertEquals(URL.getSpec(), params.url);
        assertEquals(CLIENT_NAME, params.clientName);
        assertEquals(WIDTH_PX, params.width);
        assertEquals(HEIGHT_PX, params.height);
        assertTrue(params.shouldResize);
        assertEquals(0, params.expirationIntervalMinutes);
        assertFalse(params.isTrustedSource);

        ImageFetcher.Params equivalent =
                ImageFetcher.Params.create(URL.getSpec(), CLIENT_NAME, WIDTH_PX, HEIGHT_PX);
        assertEquals(params, equivalent);
        assertEquals(params.hashCode(), equivalent.hashCode());
        ImageFetcher.Params annotated =
                ImageFetcher.Params.create(
                        URL, CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS, WIDTH_PX, HEIGHT_PX);
        assertNotEquals(params, annotated);
        assertNotEquals(annotated, params);
        assertFalse(
                ImageFetcher.Params.create(URL.getSpec(), CLIENT_NAME, 0, HEIGHT_PX).shouldResize);
    }

    @Test
    public void testResize() {
        Bitmap result = ImageFetcher.resizeImage(mBitmap, WIDTH_PX / 2, HEIGHT_PX / 2);
        assertNotEquals(result, mBitmap);
    }

    @Test
    public void testResizeBailsOutIfSizeIsZeroOrLess() {
        Bitmap result = ImageFetcher.resizeImage(mBitmap, WIDTH_PX - 1, HEIGHT_PX - 1);
        assertNotEquals(result, mBitmap);

        result = ImageFetcher.resizeImage(mBitmap, 0, HEIGHT_PX);
        assertEquals(result, mBitmap);

        result = ImageFetcher.resizeImage(mBitmap, WIDTH_PX, 0);
        assertEquals(result, mBitmap);

        result = ImageFetcher.resizeImage(mBitmap, 0, 0);
        assertEquals(result, mBitmap);

        result = ImageFetcher.resizeImage(mBitmap, -1, HEIGHT_PX);
        assertEquals(result, mBitmap);

        result = ImageFetcher.resizeImage(mBitmap, WIDTH_PX, -1);
        assertEquals(result, mBitmap);
    }

    @Test
    public void testFetchImageNoDimensionsAlias() {
        mImageFetcher.fetchImage(
                ImageFetcher.Params.create(URL, CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS),
                result -> {});

        // No arguments should alias to 0, 0.
        verify(mImageFetcher)
                .fetchImage(
                        eq(
                                ImageFetcher.Params.create(
                                        URL, CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS, 0, 0)),
                        any());
    }

    @Test
    public void testCreateParams() {
        // Verifies params without size specified.
        ImageFetcher.Params params =
                ImageFetcher.Params.create(URL, CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS);
        assertEquals(URL.getSpec(), params.url);
        assertEquals(CLIENT_NAME, params.clientName);
        assertSame(TRAFFIC_ANNOTATION_FOR_TESTS, params.trafficAnnotation);
        assertEquals(0, params.width);
        assertEquals(0, params.height);
        assertFalse(params.shouldResize);
        assertEquals(0, params.expirationIntervalMinutes);
        assertFalse(params.isTrustedSource);
        assertFalse(params.blockLocalRequests);
        assertFalse(params.boundDownloadSize);

        // Verifies params with trusted source specified.
        params =
                ImageFetcher.Params.createFromTrustedSource(
                        URL, CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS);
        assertEquals(URL.getSpec(), params.url);
        assertEquals(CLIENT_NAME, params.clientName);
        assertSame(TRAFFIC_ANNOTATION_FOR_TESTS, params.trafficAnnotation);
        assertEquals(0, params.width);
        assertEquals(0, params.height);
        assertFalse(params.shouldResize);
        assertEquals(0, params.expirationIntervalMinutes);
        assertTrue(params.isTrustedSource);
        assertFalse(params.blockLocalRequests);
        assertFalse(params.boundDownloadSize);

        // Verifies params with size.
        params =
                ImageFetcher.Params.create(
                        URL, CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS, WIDTH_PX, HEIGHT_PX);
        assertEquals(URL.getSpec(), params.url);
        assertEquals(CLIENT_NAME, params.clientName);
        assertSame(TRAFFIC_ANNOTATION_FOR_TESTS, params.trafficAnnotation);
        assertEquals(WIDTH_PX, params.width);
        assertEquals(HEIGHT_PX, params.height);
        assertTrue(params.shouldResize);
        assertEquals(0, params.expirationIntervalMinutes);
        assertFalse(params.isTrustedSource);
        assertFalse(params.blockLocalRequests);
        assertFalse(params.boundDownloadSize);

        // Verifies withLocalRequestsBlocked() and withBoundedDownloadSize() preserve all other
        // fields and compose independently.
        ImageFetcher.Params blocked = params.withLocalRequestsBlocked();
        assertEquals(URL.getSpec(), blocked.url);
        assertEquals(CLIENT_NAME, blocked.clientName);
        assertSame(TRAFFIC_ANNOTATION_FOR_TESTS, blocked.trafficAnnotation);
        assertEquals(WIDTH_PX, blocked.width);
        assertEquals(HEIGHT_PX, blocked.height);
        assertTrue(blocked.shouldResize);
        assertEquals(0, blocked.expirationIntervalMinutes);
        assertFalse(blocked.isTrustedSource);
        assertTrue(blocked.blockLocalRequests);
        assertFalse(blocked.boundDownloadSize);

        ImageFetcher.Params bounded = blocked.withBoundedDownloadSize();
        assertEquals(URL.getSpec(), bounded.url);
        assertEquals(WIDTH_PX, bounded.width);
        assertEquals(HEIGHT_PX, bounded.height);
        assertTrue(bounded.shouldResize);
        assertTrue(bounded.blockLocalRequests);
        assertTrue(bounded.boundDownloadSize);
    }

    @Test
    public void testCreateParamsWithExpirationInterval() {
        // Verifies params with expiration interval.
        ImageFetcher.Params params =
                ImageFetcher.Params.createWithExpirationInterval(
                        URL,
                        CLIENT_NAME,
                        TRAFFIC_ANNOTATION_FOR_TESTS,
                        WIDTH_PX,
                        HEIGHT_PX,
                        EXPIRATION_INTERVAL);
        assertEquals(URL.getSpec(), params.url);
        assertEquals(CLIENT_NAME, params.clientName);
        assertSame(TRAFFIC_ANNOTATION_FOR_TESTS, params.trafficAnnotation);
        assertEquals(WIDTH_PX, params.width);
        assertEquals(HEIGHT_PX, params.height);
        assertTrue(params.shouldResize);
        assertEquals(EXPIRATION_INTERVAL, params.expirationIntervalMinutes);
        assertFalse(params.isTrustedSource);
        assertFalse(params.blockLocalRequests);
        assertFalse(params.boundDownloadSize);

        ImageFetcher.Params blocked = params.withLocalRequestsBlocked();
        assertEquals(EXPIRATION_INTERVAL, blocked.expirationIntervalMinutes);
        assertTrue(blocked.blockLocalRequests);
    }

    @Test
    public void testCreateParamsNoResize() {
        ImageFetcher.Params params =
                ImageFetcher.Params.createNoResizing(
                        URL, CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS, WIDTH_PX, HEIGHT_PX);
        assertEquals(URL.getSpec(), params.url);
        assertEquals(CLIENT_NAME, params.clientName);
        assertSame(TRAFFIC_ANNOTATION_FOR_TESTS, params.trafficAnnotation);
        assertEquals(WIDTH_PX, params.width);
        assertEquals(HEIGHT_PX, params.height);
        assertFalse(params.shouldResize);
        assertEquals(0, params.expirationIntervalMinutes);
        assertFalse(params.isTrustedSource);
        assertFalse(params.blockLocalRequests);
        assertFalse(params.boundDownloadSize);

        params =
                ImageFetcher.Params.createNoResizing(
                        URL, CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS, 0, 0);
        assertEquals(URL.getSpec(), params.url);
        assertEquals(CLIENT_NAME, params.clientName);
        assertSame(TRAFFIC_ANNOTATION_FOR_TESTS, params.trafficAnnotation);
        assertEquals(0, params.width);
        assertEquals(0, params.height);
        assertFalse(params.shouldResize);
        assertEquals(0, params.expirationIntervalMinutes);
        assertFalse(params.isTrustedSource);
        assertFalse(params.blockLocalRequests);
        assertFalse(params.boundDownloadSize);

        ImageFetcher.Params blocked = params.withLocalRequestsBlocked();
        assertEquals(0, blocked.width);
        assertEquals(0, blocked.height);
        assertFalse(blocked.shouldResize);
        assertTrue(blocked.blockLocalRequests);
    }

    @Test
    public void testParamsEqual() {
        // Different URLs.
        ImageFetcher.Params params1 =
                ImageFetcher.Params.create(URL, CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS);
        ImageFetcher.Params params2 =
                ImageFetcher.Params.create(URL_2, CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS);
        assertFalse(params1.equals(params2));
        assertFalse(params2.equals(params1));
        assertNotEquals(params1.hashCode(), params2.hashCode());

        // Different width and height.
        params2 =
                ImageFetcher.Params.create(
                        URL, CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS, WIDTH_PX, HEIGHT_PX);
        assertFalse(params1.equals(params2));
        assertFalse(params2.equals(params1));
        assertNotEquals(params1.hashCode(), params2.hashCode());

        // Different expiration intervals.
        params1 =
                ImageFetcher.Params.createWithExpirationInterval(
                        URL,
                        CLIENT_NAME,
                        TRAFFIC_ANNOTATION_FOR_TESTS,
                        WIDTH_PX,
                        HEIGHT_PX,
                        EXPIRATION_INTERVAL);
        assertFalse(params1.equals(params2));
        assertFalse(params2.equals(params1));
        assertNotEquals(params1.hashCode(), params2.hashCode());

        // Difference in whether bitmap is resized (vs size being used to select frame in .ico).
        params2 =
                ImageFetcher.Params.createNoResizing(
                        URL, CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS, WIDTH_PX, HEIGHT_PX);
        assertFalse(params1.equals(params2));
        assertFalse(params2.equals(params1));

        // Same parameters comparison.
        params1 =
                ImageFetcher.Params.createNoResizing(
                        URL, CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS, WIDTH_PX, HEIGHT_PX);
        assertTrue(params1.equals(params2));
        assertTrue(params2.equals(params1));
        assertEquals(params1.hashCode(), params2.hashCode());

        // Difference in isTrustedSource.
        params1 = ImageFetcher.Params.create(URL, CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS);
        params2 =
                ImageFetcher.Params.createFromTrustedSource(
                        URL, CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS);
        assertFalse(params1.equals(params2));
        assertFalse(params2.equals(params1));
        assertNotEquals(params1.hashCode(), params2.hashCode());

        // Difference in blockLocalRequests and boundDownloadSize.
        params1 =
                ImageFetcher.Params.create(
                        URL, CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS, WIDTH_PX, HEIGHT_PX);
        params2 = params1.withLocalRequestsBlocked();
        assertFalse(params1.equals(params2));
        assertFalse(params2.equals(params1));
        assertNotEquals(params1.hashCode(), params2.hashCode());

        params2 = params1.withBoundedDownloadSize();
        assertFalse(params1.equals(params2));
        assertFalse(params2.equals(params1));
        assertNotEquals(params1.hashCode(), params2.hashCode());

        // Edge cases.
        assertFalse(params1.equals(null));
        assertFalse(params1.equals(new String("Params is not a string.")));
        assertTrue(params1.equals(params1));
    }

    @Test
    public void testConfigureDecoderForResize_fullResolutionWhenTargetNonPositive()
            throws IOException {
        byte[] pngBytes = createPngBytes(400, 200);
        int[][] targets = {{0, 0}, {100, 0}, {0, 100}, {-1, 100}, {100, -1}};
        for (int[] target : targets) {
            Bitmap decoded = decodeWithConfigureResize(pngBytes, target[0], target[1]);
            assertEquals(400, decoded.getWidth());
            assertEquals(200, decoded.getHeight());
            decoded.recycle();
        }
    }

    @Test
    public void testConfigureDecoderForResize_singleDimensionMatchSkipsResize() throws IOException {
        Bitmap widthMatch = decodeWithConfigureResize(createPngBytes(100, 200), 100, 100);
        assertEquals(100, widthMatch.getWidth());
        assertEquals(200, widthMatch.getHeight());
        widthMatch.recycle();

        Bitmap heightMatch = decodeWithConfigureResize(createPngBytes(200, 100), 100, 100);
        assertEquals(200, heightMatch.getWidth());
        assertEquals(100, heightMatch.getHeight());
        heightMatch.recycle();
    }

    @Test
    public void testConfigureDecoderForResize_exactDownscaleWhenAspectRatioMatches()
            throws IOException {
        byte[] pngBytes = createPngBytes(400, 200);

        Bitmap decoded = decodeWithConfigureResize(pngBytes, 100, 50);
        assertEquals(100, decoded.getWidth());
        assertEquals(50, decoded.getHeight());
        decoded.recycle();
    }

    @Test
    public void testConfigureDecoderForResize_downscaleAndCenterCrop() throws IOException {
        byte[] pngBytes =
                createCenterColoredPngBytes(
                        600,
                        400,
                        new Rect(100, 0, 500, 400),
                        /* outerColor= */ Color.RED,
                        /* centerColor= */ Color.BLUE);

        Bitmap decoded = decodeWithConfigureResize(pngBytes, 100, 100);
        assertEquals(100, decoded.getWidth());
        assertEquals(100, decoded.getHeight());
        assertAllPixelsColor(decoded, Color.BLUE);
        decoded.recycle();
    }

    @Test
    public void testConfigureDecoderForResize_portraitDownscaleAndCenterCrop() throws IOException {
        byte[] pngBytes =
                createCenterColoredPngBytes(
                        400,
                        600,
                        new Rect(0, 100, 400, 500),
                        /* outerColor= */ Color.RED,
                        /* centerColor= */ Color.BLUE);

        Bitmap decoded = decodeWithConfigureResize(pngBytes, 100, 100);
        assertEquals(100, decoded.getWidth());
        assertEquals(100, decoded.getHeight());
        assertAllPixelsColor(decoded, Color.BLUE);
        decoded.recycle();
    }

    @Test
    public void testConfigureDecoderForResize_upscaleAndCenterCropWhenSmallerThanTarget()
            throws IOException {
        byte[] pngBytes = createPngBytes(50, 40);

        Bitmap decoded = decodeWithConfigureResize(pngBytes, 100, 100);
        assertEquals(100, decoded.getWidth());
        assertEquals(100, decoded.getHeight());
        decoded.recycle();
    }

    @Test
    public void testConfigureDecoderForResize_extremeAspectRatioSkipsOversizedScale()
            throws IOException {
        byte[] pngBytes = createPngBytes(1, 10000);

        Bitmap decoded = decodeWithConfigureResize(pngBytes, 300, 300);
        assertEquals(1, decoded.getWidth());
        assertEquals(10000, decoded.getHeight());
        decoded.recycle();
    }

    private byte[] createPngBytes(int width, int height) {
        Bitmap bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        return compressToPngBytes(bitmap);
    }

    private byte[] compressToPngBytes(Bitmap bitmap) {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        try {
            bitmap.compress(Bitmap.CompressFormat.PNG, 100, out);
            return out.toByteArray();
        } finally {
            bitmap.recycle();
        }
    }

    private byte[] createCenterColoredPngBytes(
            int width, int height, Rect centerRect, int outerColor, int centerColor) {
        Bitmap bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        bitmap.eraseColor(outerColor);
        Canvas canvas = new Canvas(bitmap);
        Paint paint = new Paint();
        paint.setColor(centerColor);
        canvas.drawRect(centerRect, paint);
        return compressToPngBytes(bitmap);
    }

    private Bitmap decodeWithConfigureResize(byte[] pngBytes, int targetWidth, int targetHeight)
            throws IOException {
        return ImageDecoder.decodeBitmap(
                ImageDecoder.createSource(ByteBuffer.wrap(pngBytes)),
                (decoder, info, src) -> {
                    ImageFetcher.configureDecoderForResize(
                            decoder, info, targetWidth, targetHeight);
                    assertEquals(ImageDecoder.ALLOCATOR_SOFTWARE, decoder.getAllocator());
                });
    }

    private void assertAllPixelsColor(Bitmap bitmap, int expectedColor) {
        for (int x = 0; x < bitmap.getWidth(); x++) {
            for (int y = 0; y < bitmap.getHeight(); y++) {
                assertEquals(expectedColor, bitmap.getPixel(x, y));
            }
        }
    }
}
