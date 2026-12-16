// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.image_fetcher;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;

import static org.chromium.net.NetworkTrafficAnnotationTag.TRAFFIC_ANNOTATION_FOR_TESTS;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.invocation.InvocationOnMock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.GraphicsMode;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.net.NetError;
import org.chromium.ui.test.util.MockitoHelper;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

/** Unit tests for CachedImageFetcher. */
@RunWith(BaseRobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class CachedImageFetcherTest {
    private static final String UMA_CLIENT_NAME = "TestUmaClient";
    private static final String URL = JUnitTestGURLs.RED_1.getSpec();
    private static final String PATH = "test/path/cache/test.png";
    private static final int WIDTH_PX = 10;
    private static final int HEIGHT_PX = 20;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Rule public TemporaryFolder mTempFolder = new TemporaryFolder();
    @Mock ImageFetcherBridge mBridge;
    @Mock CachedImageFetcher.ImageLoader mImageLoader;
    @Mock Callback<Bitmap> mBitmapCallback;
    @Mock Callback<ImageFetchResult> mImageFetchResultCallback;
    @Mock Callback<ImageDataFetchResult> mGifCallback;

    CachedImageFetcher mCachedImageFetcher;
    Bitmap mBitmap;
    byte[] mTestGifData;
    ImageDataFetchResult mImageDataFetchResult;

    @Before
    public void setUp() {
        doReturn(PATH).when(mBridge).getFilePath(URL);
        mCachedImageFetcher = new CachedImageFetcher(mBridge, mImageLoader);

        mBitmap = Bitmap.createBitmap(WIDTH_PX, HEIGHT_PX, Bitmap.Config.ARGB_8888);
        mTestGifData = new byte[] {1, 2, 3};
        mImageDataFetchResult =
                new ImageDataFetchResult(
                        mTestGifData,
                        new RequestMetadata(
                                "image/gif", 200, NetError.OK, "test_content_location_header"));
        ArgumentCaptor<Callback<Bitmap>> bitmapCallbackCaptor = MockitoHelper.callbackCaptor();
        doAnswer(
                        (InvocationOnMock invocation) -> {
                            bitmapCallbackCaptor.getValue().onResult(mBitmap);
                            return null;
                        })
                .when(mBridge)
                .fetchImage(anyInt(), any(), bitmapCallbackCaptor.capture());

        ArgumentCaptor<Callback<ImageFetchResult>> imageFetchResultCallbackCaptor =
                MockitoHelper.callbackCaptor();
        doAnswer(
                        (InvocationOnMock invocation) -> {
                            imageFetchResultCallbackCaptor
                                    .getValue()
                                    .onResult(
                                            new ImageFetchResult(
                                                    mBitmap,
                                                    new RequestMetadata(
                                                            "image/png", 200, NetError.OK, "")));
                            return null;
                        })
                .when(mBridge)
                .fetchImageWithRequestMetadata(
                        anyInt(), any(), imageFetchResultCallbackCaptor.capture());

        ArgumentCaptor<Callback<ImageDataFetchResult>> gifCallbackCaptor =
                MockitoHelper.callbackCaptor();
        doAnswer(
                        (InvocationOnMock invocation) -> {
                            gifCallbackCaptor.getValue().onResult(mImageDataFetchResult);
                            return null;
                        })
                .when(mBridge)
                .fetchGif(
                        anyInt(),
                        eq(
                                ImageFetcher.Params.create(
                                        URL, UMA_CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS)),
                        gifCallbackCaptor.capture());
    }

    @Test
    public void testFetchImage_fileNotFoundOnDisk() {
        doReturn(null).when(mImageLoader).tryToLoadImageFromDisk(PATH, WIDTH_PX, HEIGHT_PX);

        ImageFetcher.Params params =
                ImageFetcher.Params.create(
                        URL, UMA_CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS, WIDTH_PX, HEIGHT_PX);
        mCachedImageFetcher.fetchImage(params, mBitmapCallback);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mBitmapCallback).onResult(mBitmap);
        verify(mBridge).reportEvent(UMA_CLIENT_NAME, ImageFetcherEvent.CACHE_MISS);
        verify(mBridge).fetchImage(eq(ImageFetcherConfig.DISK_CACHE_ONLY), eq(params), any());
        verify(mBridge, never()).updateImageMetadata(any());
    }

    @Test
    public void testFetchImage_nullFilePathSkipsCacheMissEvent() {
        doReturn(null).when(mBridge).getFilePath(URL);
        doReturn(null).when(mImageLoader).tryToLoadImageFromDisk(null, WIDTH_PX, HEIGHT_PX);

        ImageFetcher.Params params =
                ImageFetcher.Params.create(
                        URL, UMA_CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS, WIDTH_PX, HEIGHT_PX);
        mCachedImageFetcher.fetchImage(params, mBitmapCallback);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mBitmapCallback).onResult(mBitmap);
        verify(mBridge, never()).reportEvent(UMA_CLIENT_NAME, ImageFetcherEvent.CACHE_MISS);
        verify(mBridge).fetchImage(eq(ImageFetcherConfig.DISK_CACHE_ONLY), eq(params), any());
        verify(mBridge, never()).updateImageMetadata(any());
    }

    @Test
    public void testFetchImage_fileFoundOnDisk_imageNotResized() {
        doReturn(mBitmap).when(mImageLoader).tryToLoadImageFromDisk(PATH, 0, 0);

        ImageFetcher.Params params =
                ImageFetcher.Params.createNoResizing(
                        new GURL(URL),
                        UMA_CLIENT_NAME,
                        TRAFFIC_ANNOTATION_FOR_TESTS,
                        WIDTH_PX + 1,
                        HEIGHT_PX + 1);
        mCachedImageFetcher.fetchImage(params, mBitmapCallback);
        RobolectricUtil.runAllBackgroundAndUi();

        // Unresized bitmap should be returned.
        ArgumentCaptor<Bitmap> bitmapCaptor = ArgumentCaptor.forClass(Bitmap.class);
        verify(mBitmapCallback).onResult(bitmapCaptor.capture());
        Assert.assertEquals(mBitmap, bitmapCaptor.getValue());

        verify(mImageLoader).tryToLoadImageFromDisk(PATH, 0, 0);
        verify(mBridge, never())
                .fetchImage(eq(ImageFetcherConfig.DISK_CACHE_ONLY), eq(params), any());
        verify(mBridge).reportEvent(UMA_CLIENT_NAME, ImageFetcherEvent.JAVA_DISK_CACHE_HIT);
        verify(mBridge).reportCacheHitTime(eq(UMA_CLIENT_NAME), anyLong());
        verify(mBridge).updateImageMetadata(URL);
    }

    @Test
    public void testFetchImage_fileFoundOnDisk_imageResized() {
        doReturn(mBitmap)
                .when(mImageLoader)
                .tryToLoadImageFromDisk(PATH, WIDTH_PX + 1, HEIGHT_PX + 1);

        ImageFetcher.Params params =
                ImageFetcher.Params.create(
                        URL,
                        UMA_CLIENT_NAME,
                        TRAFFIC_ANNOTATION_FOR_TESTS,
                        WIDTH_PX + 1,
                        HEIGHT_PX + 1);
        mCachedImageFetcher.fetchImage(params, mBitmapCallback);
        RobolectricUtil.runAllBackgroundAndUi();

        // ImageLoader handles resizing on the background thread; the bitmap is forwarded directly.
        ArgumentCaptor<Bitmap> bitmapCaptor = ArgumentCaptor.forClass(Bitmap.class);
        verify(mBitmapCallback).onResult(bitmapCaptor.capture());
        Assert.assertEquals(mBitmap, bitmapCaptor.getValue());

        verify(mImageLoader).tryToLoadImageFromDisk(PATH, WIDTH_PX + 1, HEIGHT_PX + 1);
        verify(mBridge, never())
                .fetchImage(eq(ImageFetcherConfig.DISK_CACHE_ONLY), eq(params), any());
        verify(mBridge).reportEvent(UMA_CLIENT_NAME, ImageFetcherEvent.JAVA_DISK_CACHE_HIT);
        verify(mBridge).reportCacheHitTime(eq(UMA_CLIENT_NAME), anyLong());
        verify(mBridge).updateImageMetadata(URL);
    }

    @Test
    public void testFetchImageWithRequestMetadata_fileFoundOnDisk_imageResized() {
        doReturn(mBitmap)
                .when(mImageLoader)
                .tryToLoadImageFromDisk(PATH, WIDTH_PX + 1, HEIGHT_PX + 1);

        ImageFetcher.Params params =
                ImageFetcher.Params.create(
                        URL,
                        UMA_CLIENT_NAME,
                        TRAFFIC_ANNOTATION_FOR_TESTS,
                        WIDTH_PX + 1,
                        HEIGHT_PX + 1);
        mCachedImageFetcher.fetchImageWithRequestMetadata(params, mImageFetchResultCallback);
        RobolectricUtil.runAllBackgroundAndUi();

        ArgumentCaptor<ImageFetchResult> resultCaptor =
                ArgumentCaptor.forClass(ImageFetchResult.class);
        verify(mImageFetchResultCallback).onResult(resultCaptor.capture());
        Assert.assertEquals(mBitmap, resultCaptor.getValue().imageBitmap);

        verify(mImageLoader).tryToLoadImageFromDisk(PATH, WIDTH_PX + 1, HEIGHT_PX + 1);
        verify(mBridge, never())
                .fetchImageWithRequestMetadata(
                        eq(ImageFetcherConfig.DISK_CACHE_ONLY), eq(params), any());
        verify(mBridge).reportEvent(UMA_CLIENT_NAME, ImageFetcherEvent.JAVA_DISK_CACHE_HIT);
        verify(mBridge).reportCacheHitTime(eq(UMA_CLIENT_NAME), anyLong());
        verify(mBridge).updateImageMetadata(URL);
    }

    @Test
    public void testFetchImageWithRequestMetadata_fileNotFoundOnDisk() {
        doReturn(null).when(mImageLoader).tryToLoadImageFromDisk(PATH, WIDTH_PX, HEIGHT_PX);

        ImageFetcher.Params params =
                ImageFetcher.Params.create(
                        URL, UMA_CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS, WIDTH_PX, HEIGHT_PX);
        mCachedImageFetcher.fetchImageWithRequestMetadata(params, mImageFetchResultCallback);
        RobolectricUtil.runAllBackgroundAndUi();

        ArgumentCaptor<ImageFetchResult> resultCaptor =
                ArgumentCaptor.forClass(ImageFetchResult.class);
        verify(mImageFetchResultCallback).onResult(resultCaptor.capture());
        Assert.assertEquals(mBitmap, resultCaptor.getValue().imageBitmap);
        verify(mBridge).reportEvent(UMA_CLIENT_NAME, ImageFetcherEvent.CACHE_MISS);
        verify(mBridge)
                .fetchImageWithRequestMetadata(
                        eq(ImageFetcherConfig.DISK_CACHE_ONLY), eq(params), any());
        verify(mBridge, never()).updateImageMetadata(any());
    }

    @Test
    public void testFetchImageWithRequestMetadata_createNoResizing_passesZeroTargetDimensions() {
        doReturn(mBitmap).when(mImageLoader).tryToLoadImageFromDisk(PATH, 0, 0);

        ImageFetcher.Params params =
                ImageFetcher.Params.createNoResizing(
                        new GURL(URL),
                        UMA_CLIENT_NAME,
                        TRAFFIC_ANNOTATION_FOR_TESTS,
                        WIDTH_PX + 1,
                        HEIGHT_PX + 1);
        mCachedImageFetcher.fetchImageWithRequestMetadata(params, mImageFetchResultCallback);
        RobolectricUtil.runAllBackgroundAndUi();

        ArgumentCaptor<ImageFetchResult> resultCaptor =
                ArgumentCaptor.forClass(ImageFetchResult.class);
        verify(mImageFetchResultCallback).onResult(resultCaptor.capture());
        Assert.assertEquals(mBitmap, resultCaptor.getValue().imageBitmap);

        verify(mImageLoader).tryToLoadImageFromDisk(PATH, 0, 0);
        verify(mBridge, never())
                .fetchImageWithRequestMetadata(
                        eq(ImageFetcherConfig.DISK_CACHE_ONLY), eq(params), any());
        verify(mBridge).reportEvent(UMA_CLIENT_NAME, ImageFetcherEvent.JAVA_DISK_CACHE_HIT);
        verify(mBridge).reportCacheHitTime(eq(UMA_CLIENT_NAME), anyLong());
        verify(mBridge).updateImageMetadata(URL);
    }

    @Test
    public void testFetchGif_fileNotFoundOnDisk() {
        doReturn(null).when(mImageLoader).tryToLoadGifFromDisk(PATH);

        ImageFetcher.Params params =
                ImageFetcher.Params.create(URL, UMA_CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS);
        mCachedImageFetcher.fetchGif(params, mGifCallback);
        RobolectricUtil.runAllBackgroundAndUi();

        ArgumentCaptor<ImageDataFetchResult> gifCaptor =
                ArgumentCaptor.forClass(ImageDataFetchResult.class);
        verify(mGifCallback).onResult(gifCaptor.capture());
        Assert.assertArrayEquals(mTestGifData, gifCaptor.getValue().imageData);

        verify(mBridge).reportEvent(UMA_CLIENT_NAME, ImageFetcherEvent.CACHE_MISS);
        verify(mBridge).fetchGif(eq(ImageFetcherConfig.DISK_CACHE_ONLY), eq(params), any());
        verify(mBridge, never()).updateImageMetadata(any());
    }

    @Test
    public void testFetchGif_fileFoundOnDisk() {
        doReturn(mTestGifData).when(mImageLoader).tryToLoadGifFromDisk(PATH);

        ImageFetcher.Params params =
                ImageFetcher.Params.create(URL, UMA_CLIENT_NAME, TRAFFIC_ANNOTATION_FOR_TESTS);
        mCachedImageFetcher.fetchGif(params, mGifCallback);
        RobolectricUtil.runAllBackgroundAndUi();

        ArgumentCaptor<ImageDataFetchResult> gifCaptor =
                ArgumentCaptor.forClass(ImageDataFetchResult.class);
        verify(mGifCallback).onResult(gifCaptor.capture());
        Assert.assertArrayEquals(mTestGifData, gifCaptor.getValue().imageData);

        verify(mBridge, never())
                .fetchGif(eq(ImageFetcherConfig.DISK_CACHE_ONLY), eq(params), any());
        verify(mBridge).reportEvent(UMA_CLIENT_NAME, ImageFetcherEvent.JAVA_DISK_CACHE_HIT);
        verify(mBridge).reportCacheHitTime(eq(UMA_CLIENT_NAME), anyLong());
        verify(mBridge).updateImageMetadata(URL);
    }

    @Test
    public void testClear() {
        // Clear does nothing in CachedImageFetcher.
        mCachedImageFetcher.clear();
        verifyNoMoreInteractions(mBridge);
    }

    @Test
    public void testDestroy() {
        // Destroy does nothing in CachedImageFetcher.
        mCachedImageFetcher.destroy();
        verifyNoMoreInteractions(mBridge);
    }

    @Test
    public void testGetConfig() {
        Assert.assertEquals(ImageFetcherConfig.DISK_CACHE_ONLY, mCachedImageFetcher.getConfig());
    }

    @Test
    public void testImageLoader_decodesAndResizesDiskFile() throws IOException {
        CachedImageFetcher.ImageLoader imageLoader = new CachedImageFetcher.ImageLoader();

        String resizedPath =
                createCenterColoredPngFile(600, 400, 100, 0, 500, 400, Color.RED, Color.BLUE);
        Bitmap resized = imageLoader.tryToLoadImageFromDisk(resizedPath, 100, 100);
        Assert.assertNotNull(resized);
        Assert.assertEquals(100, resized.getWidth());
        Assert.assertEquals(100, resized.getHeight());
        for (int x = 0; x < 100; x++) {
            for (int y = 0; y < 100; y++) {
                Assert.assertEquals(Color.BLUE, resized.getPixel(x, y));
            }
        }
        resized.recycle();

        String unresizedPath = createTempPngFile(400, 200);
        Bitmap unresized = imageLoader.tryToLoadImageFromDisk(unresizedPath, 0, 0);
        Assert.assertNotNull(unresized);
        Assert.assertEquals(400, unresized.getWidth());
        Assert.assertEquals(200, unresized.getHeight());
        unresized.recycle();
    }

    @Test
    public void testImageLoader_missingNullOrCorruptFileReturnsNull() throws IOException {
        CachedImageFetcher.ImageLoader imageLoader = new CachedImageFetcher.ImageLoader();

        Assert.assertNull(imageLoader.tryToLoadImageFromDisk(null, 100, 100));

        String missingPath = new File(mTempFolder.getRoot(), "missing.png").getAbsolutePath();
        Assert.assertNull(imageLoader.tryToLoadImageFromDisk(missingPath, 100, 100));

        File corruptFile = mTempFolder.newFile("corrupt.png");
        try (FileOutputStream out = new FileOutputStream(corruptFile)) {
            out.write("not a valid png".getBytes(StandardCharsets.UTF_8));
        }
        Assert.assertNull(
                imageLoader.tryToLoadImageFromDisk(corruptFile.getAbsolutePath(), 100, 100));
    }

    private String saveTempPngFile(Bitmap bitmap) throws IOException {
        File file = mTempFolder.newFile();
        try (FileOutputStream out = new FileOutputStream(file)) {
            bitmap.compress(Bitmap.CompressFormat.PNG, 100, out);
        } finally {
            bitmap.recycle();
        }
        return file.getAbsolutePath();
    }

    private String createTempPngFile(int width, int height) throws IOException {
        return saveTempPngFile(Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888));
    }

    private String createCenterColoredPngFile(
            int width,
            int height,
            int left,
            int top,
            int right,
            int bottom,
            int outerColor,
            int centerColor)
            throws IOException {
        Bitmap bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        bitmap.eraseColor(outerColor);
        Canvas canvas = new Canvas(bitmap);
        Paint paint = new Paint();
        paint.setColor(centerColor);
        canvas.drawRect(left, top, right, bottom, paint);
        return saveTempPngFile(bitmap);
    }
}
