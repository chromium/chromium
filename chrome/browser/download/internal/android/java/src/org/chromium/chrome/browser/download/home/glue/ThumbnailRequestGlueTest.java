// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.home.glue;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.graphics.Bitmap;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.offline_items_collection.ContentId;
import org.chromium.components.offline_items_collection.OfflineContentProvider;
import org.chromium.components.offline_items_collection.OfflineItem;
import org.chromium.components.offline_items_collection.OfflineItemVisuals;
import org.chromium.components.offline_items_collection.VisualsCallback;
import org.chromium.ui.display.DisplayAndroid;

/** Unit tests for {@link ThumbnailRequestGlue}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ThumbnailRequestGlueTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private OfflineContentProvider mProvider;
    @Mock private VisualsCallback mVisualsCallback;
    @Mock private Callback<Bitmap> mBitmapCallback;
    @Mock private DisplayAndroid mDisplayAndroid;

    private OfflineItem mItem;

    @Before
    public void setUp() {
        mItem = new OfflineItem();
        mItem.id = new ContentId("LEGACY_DOWNLOAD", "item-42");
        mItem.filePath = "/storage/emulated/0/Download/photo.png";
        mItem.mimeType = "image/png";

        DisplayAndroid.setNonMultiDisplayForTesting(mDisplayAndroid);
    }

    private ThumbnailRequestGlue createRequest(
            int iconWidthPx, int iconHeightPx, float maxThumbnailScaleFactor) {
        return new ThumbnailRequestGlue(
                mProvider,
                mItem,
                iconWidthPx,
                iconHeightPx,
                maxThumbnailScaleFactor,
                mVisualsCallback);
    }

    private VisualsCallback requestThumbnailAndCaptureVisualsCallback(
            ThumbnailRequestGlue request) {
        assertTrue(request.getThumbnail(mBitmapCallback));
        ArgumentCaptor<VisualsCallback> captor = ArgumentCaptor.forClass(VisualsCallback.class);
        verify(mProvider).getVisualsForItem(eq(mItem.id), captor.capture());
        return captor.getValue();
    }

    @Test
    public void testAccessors_delegateToItemAndIconWidth() {
        ThumbnailRequestGlue request =
                createRequest(
                        /* iconWidthPx= */ 128,
                        /* iconHeightPx= */ 96,
                        /* maxThumbnailScaleFactor= */ 2.0f);

        assertEquals("/storage/emulated/0/Download/photo.png", request.getFilePath());
        assertEquals("image/png", request.getMimeType());
        assertEquals("item-42", request.getContentId());
        assertEquals(128, request.getIconSize());
    }

    @Test
    public void testOnThumbnailRetrieved_nonNullBitmap_passesVisualsWithIcon() {
        ThumbnailRequestGlue request =
                createRequest(
                        /* iconWidthPx= */ 100,
                        /* iconHeightPx= */ 100,
                        /* maxThumbnailScaleFactor= */ 2.0f);
        Bitmap bitmap = Bitmap.createBitmap(50, 50, Bitmap.Config.ARGB_8888);

        request.onThumbnailRetrieved("item-42", bitmap);

        ArgumentCaptor<OfflineItemVisuals> visualsCaptor =
                ArgumentCaptor.forClass(OfflineItemVisuals.class);
        verify(mVisualsCallback).onVisualsAvailable(eq(mItem.id), visualsCaptor.capture());
        OfflineItemVisuals visuals = visualsCaptor.getValue();
        assertNotNull(visuals);
        assertSame(bitmap, visuals.icon);
    }

    @Test
    public void testOnThumbnailRetrieved_nullBitmap_passesNullVisuals() {
        ThumbnailRequestGlue request =
                createRequest(
                        /* iconWidthPx= */ 100,
                        /* iconHeightPx= */ 100,
                        /* maxThumbnailScaleFactor= */ 2.0f);

        request.onThumbnailRetrieved("item-42", null);

        verify(mVisualsCallback).onVisualsAvailable(mItem.id, null);
    }

    @Test
    public void testGetThumbnail_nullVisuals_doesNotInvokeCallback() {
        ThumbnailRequestGlue request =
                createRequest(
                        /* iconWidthPx= */ 100,
                        /* iconHeightPx= */ 100,
                        /* maxThumbnailScaleFactor= */ 2.0f);

        VisualsCallback visualsCallback = requestThumbnailAndCaptureVisualsCallback(request);
        visualsCallback.onVisualsAvailable(mItem.id, null);

        verify(mBitmapCallback, never()).onResult(any());
    }

    @Test
    public void testGetThumbnail_visualsWithNullIcon_doesNotInvokeCallback() {
        ThumbnailRequestGlue request =
                createRequest(
                        /* iconWidthPx= */ 100,
                        /* iconHeightPx= */ 100,
                        /* maxThumbnailScaleFactor= */ 2.0f);

        VisualsCallback visualsCallback = requestThumbnailAndCaptureVisualsCallback(request);
        visualsCallback.onVisualsAvailable(mItem.id, new OfflineItemVisuals());

        verify(mBitmapCallback, never()).onResult(any());
    }

    @Test
    public void testGetThumbnail_bitmapSmallerThanIcon_returnsSameInstance() {
        ThumbnailRequestGlue request =
                createRequest(
                        /* iconWidthPx= */ 100,
                        /* iconHeightPx= */ 100,
                        /* maxThumbnailScaleFactor= */ 2.0f);
        Bitmap bitmap = Bitmap.createBitmap(80, 60, Bitmap.Config.ARGB_8888);
        OfflineItemVisuals visuals = new OfflineItemVisuals();
        visuals.icon = bitmap;

        VisualsCallback visualsCallback = requestThumbnailAndCaptureVisualsCallback(request);
        visualsCallback.onVisualsAvailable(mItem.id, visuals);

        ArgumentCaptor<Bitmap> resultCaptor = ArgumentCaptor.forClass(Bitmap.class);
        verify(mBitmapCallback).onResult(resultCaptor.capture());
        assertSame(bitmap, resultCaptor.getValue());
    }

    @Test
    public void testGetThumbnail_minDimensionExceedsIconWidth_fitsAspectRatio() {
        when(mDisplayAndroid.getDipScale()).thenReturn(1.0f);
        ThumbnailRequestGlue request =
                createRequest(
                        /* iconWidthPx= */ 100,
                        /* iconHeightPx= */ 100,
                        /* maxThumbnailScaleFactor= */ 2.0f);
        Bitmap bitmap = Bitmap.createBitmap(400, 200, Bitmap.Config.ARGB_8888);
        OfflineItemVisuals visuals = new OfflineItemVisuals();
        visuals.icon = bitmap;

        VisualsCallback visualsCallback = requestThumbnailAndCaptureVisualsCallback(request);
        visualsCallback.onVisualsAvailable(mItem.id, visuals);

        ArgumentCaptor<Bitmap> resultCaptor = ArgumentCaptor.forClass(Bitmap.class);
        verify(mBitmapCallback).onResult(resultCaptor.capture());
        Bitmap result = resultCaptor.getValue();
        assertNotSame(bitmap, result);
        assertEquals(200, result.getWidth());
        assertEquals(100, result.getHeight());
    }

    @Test
    public void testGetThumbnail_downscaleSkippedWhenDipScaleBelowMax() {
        when(mDisplayAndroid.getDipScale()).thenReturn(1.0f);
        // width > iconWidthPx && height > iconHeightPx, but min(width, height) <= iconWidthPx so
        // the aspect-ratio fit branch does not overwrite the downscale result.
        ThumbnailRequestGlue request =
                createRequest(
                        /* iconWidthPx= */ 200,
                        /* iconHeightPx= */ 50,
                        /* maxThumbnailScaleFactor= */ 2.0f);
        Bitmap bitmap = Bitmap.createBitmap(300, 150, Bitmap.Config.ARGB_8888);
        OfflineItemVisuals visuals = new OfflineItemVisuals();
        visuals.icon = bitmap;

        VisualsCallback visualsCallback = requestThumbnailAndCaptureVisualsCallback(request);
        visualsCallback.onVisualsAvailable(mItem.id, visuals);

        ArgumentCaptor<Bitmap> resultCaptor = ArgumentCaptor.forClass(Bitmap.class);
        verify(mBitmapCallback).onResult(resultCaptor.capture());
        Bitmap result = resultCaptor.getValue();
        assertSame(bitmap, result);
        assertEquals(300, result.getWidth());
        assertEquals(150, result.getHeight());
    }

    @Test
    public void testGetThumbnail_downscaleAppliedWhenDipScaleExceedsMax() {
        when(mDisplayAndroid.getDipScale()).thenReturn(3.0f);
        // width > iconWidthPx && height > iconHeightPx, with min(width, height) <= iconWidthPx so
        // downscaleThumbnailSize(300)=200 and downscaleThumbnailSize(150)=100 are observable.
        ThumbnailRequestGlue request =
                createRequest(
                        /* iconWidthPx= */ 200,
                        /* iconHeightPx= */ 50,
                        /* maxThumbnailScaleFactor= */ 2.0f);
        Bitmap bitmap = Bitmap.createBitmap(300, 150, Bitmap.Config.ARGB_8888);
        OfflineItemVisuals visuals = new OfflineItemVisuals();
        visuals.icon = bitmap;

        VisualsCallback visualsCallback = requestThumbnailAndCaptureVisualsCallback(request);
        visualsCallback.onVisualsAvailable(mItem.id, visuals);

        ArgumentCaptor<Bitmap> resultCaptor = ArgumentCaptor.forClass(Bitmap.class);
        verify(mBitmapCallback).onResult(resultCaptor.capture());
        Bitmap result = resultCaptor.getValue();
        assertNotSame(bitmap, result);
        assertEquals(200, result.getWidth());
        assertEquals(100, result.getHeight());
    }
}
