// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.DownloadManager;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.SharedPreferences;
import android.database.MatrixCursor;
import android.net.Uri;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Shadows;
import org.robolectric.shadows.ShadowDownloadManager.ShadowRequest;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.download.DownloadManagerBridge.DownloadEnqueueRequest;
import org.chromium.chrome.browser.download.DownloadManagerBridge.DownloadEnqueueResponse;
import org.chromium.chrome.browser.download.DownloadManagerBridge.DownloadQueryResult;
import org.chromium.components.browser_ui.util.DownloadUtils;

import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for {@link DownloadManagerBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DownloadManagerBridgeTest {
    private static final String GUID = "guid";
    private static final long DOWNLOAD_ID = 42L;
    private static final Uri CONTENT_URI = Uri.parse("content://downloads/42");
    private static final String[] COLUMNS = {
        DownloadManager.COLUMN_STATUS,
        DownloadManager.COLUMN_TITLE,
        DownloadManager.COLUMN_REASON,
        DownloadManager.COLUMN_LAST_MODIFIED_TIMESTAMP,
        DownloadManager.COLUMN_BYTES_DOWNLOADED_SO_FAR,
        DownloadManager.COLUMN_TOTAL_SIZE_BYTES,
        DownloadManager.COLUMN_LOCAL_URI
    };

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private DownloadManager mDownloadManager;
    @Mock private DownloadManagerBridge.Natives mNatives;

    private SharedPreferences mPrefs;

    @Before
    public void setUp() {
        Context baseContext = ContextUtils.getApplicationContext();
        ContextUtils.initApplicationContextForTests(
                new ContextWrapper(baseContext) {
                    @Override
                    public Object getSystemService(String name) {
                        return Context.DOWNLOAD_SERVICE.equals(name)
                                ? mDownloadManager
                                : super.getSystemService(name);
                    }
                });
        DownloadManagerBridgeJni.setInstanceForTesting(mNatives);
        mPrefs = baseContext.getSharedPreferences("download_id_mappings", Context.MODE_PRIVATE);
    }

    private DownloadQueryResult query() {
        AtomicReference<DownloadQueryResult> result = new AtomicReference<>();
        DownloadManagerBridge.queryDownloadResult(DOWNLOAD_ID, result::set);
        RobolectricUtil.runAllBackgroundAndUi();
        return result.get();
    }

    private DownloadEnqueueResponse enqueue(DownloadEnqueueRequest request) {
        AtomicReference<DownloadEnqueueResponse> response = new AtomicReference<>();
        DownloadManagerBridge.enqueueNewDownload(request, response::set);
        RobolectricUtil.runAllBackgroundAndUi();
        return response.get();
    }

    private static DownloadEnqueueRequest newRequest(String url, boolean notifyCompleted) {
        DownloadEnqueueRequest request = new DownloadEnqueueRequest();
        request.url = url;
        request.fileName = "file.apk";
        request.mimeType = "application/octet-stream";
        request.cookie = "cookie";
        request.referrer = "https://referrer.com";
        request.userAgent = "agent";
        request.notifyCompleted = notifyCompleted;
        return request;
    }

    private MatrixCursor cursorWithRow(int status, int reason, String localUri) {
        MatrixCursor cursor = new MatrixCursor(COLUMNS);
        cursor.addRow(new Object[] {status, "file.pdf", reason, 1000L, 50L, 100L, localUri});
        return cursor;
    }

    @Test
    public void testGetDownloadIdForDownloadGuid() {
        assertEquals(
                DownloadUtils.INVALID_SYSTEM_DOWNLOAD_ID,
                DownloadManagerBridge.getDownloadIdForDownloadGuid(GUID));
        mPrefs.edit().putLong(GUID, DOWNLOAD_ID).apply();
        assertEquals(DOWNLOAD_ID, DownloadManagerBridge.getDownloadIdForDownloadGuid(GUID));
    }

    @Test
    public void testRemoveCompletedDownload_removesMappingAndSystemDownload() {
        mPrefs.edit().putLong(GUID, DOWNLOAD_ID).apply();
        DownloadManagerBridge.removeCompletedDownload(GUID, /* externallyRemoved= */ false);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mDownloadManager).remove(DOWNLOAD_ID);
        assertFalse(mPrefs.contains(GUID));
    }

    @Test
    public void testRemoveCompletedDownload_externallyRemoved_keepsSystemDownload() {
        mPrefs.edit().putLong(GUID, DOWNLOAD_ID).apply();
        DownloadManagerBridge.removeCompletedDownload(GUID, /* externallyRemoved= */ true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mDownloadManager, never()).remove(anyLong());
        assertFalse(mPrefs.contains(GUID));
    }

    @Test
    public void testRemoveCompletedDownload_unknownGuid() {
        DownloadManagerBridge.removeCompletedDownload(GUID, /* externallyRemoved= */ false);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mDownloadManager, never()).remove(anyLong());
    }

    @Test
    public void testQueryDownloadResult_nullCursor() {
        when(mDownloadManager.query(any())).thenReturn(null);

        DownloadQueryResult result = query();
        assertEquals(DOWNLOAD_ID, result.downloadId);
        assertEquals(DownloadStatus.CANCELLED, result.downloadStatus);
        verify(mDownloadManager, never()).getUriForDownloadedFile(anyLong());
    }

    @Test
    public void testQueryDownloadResult_complete() {
        MatrixCursor cursor =
                cursorWithRow(DownloadManager.STATUS_SUCCESSFUL, 0, "file:///sdcard/file.pdf");
        when(mDownloadManager.query(any())).thenReturn(cursor);
        when(mDownloadManager.getUriForDownloadedFile(DOWNLOAD_ID)).thenReturn(CONTENT_URI);
        when(mDownloadManager.getMimeTypeForDownloadedFile(DOWNLOAD_ID))
                .thenReturn("application/pdf");

        DownloadQueryResult result = query();
        assertEquals(DownloadStatus.COMPLETE, result.downloadStatus);
        assertEquals("file.pdf", result.fileName);
        assertEquals(1000L, result.lastModifiedTime);
        assertEquals(50L, result.bytesDownloaded);
        assertEquals(100L, result.bytesTotal);
        assertEquals("/sdcard/file.pdf", result.filePath);
        assertEquals(CONTENT_URI, result.contentUri);
        assertEquals("application/pdf", result.mimeType);
        assertTrue(cursor.isClosed());
    }

    @Test
    public void testQueryDownloadResult_failed() {
        when(mDownloadManager.query(any()))
                .thenReturn(
                        cursorWithRow(
                                DownloadManager.STATUS_FAILED,
                                DownloadManager.ERROR_INSUFFICIENT_SPACE,
                                null));

        DownloadQueryResult result = query();
        assertEquals(DownloadStatus.FAILED, result.downloadStatus);
        assertEquals(DownloadManager.ERROR_INSUFFICIENT_SPACE, result.failureReason);
        assertNull(result.filePath);
    }

    @Test
    public void testQueryDownloadResult_pausedAndRunningAreInProgress() {
        when(mDownloadManager.query(any()))
                .thenReturn(cursorWithRow(DownloadManager.STATUS_PAUSED, 0, ""))
                .thenReturn(cursorWithRow(DownloadManager.STATUS_RUNNING, 0, ""));

        assertEquals(DownloadStatus.IN_PROGRESS, query().downloadStatus);
        assertEquals(DownloadStatus.IN_PROGRESS, query().downloadStatus);
    }

    @Test
    public void testQueryDownloadResult_emptyCursor() {
        MatrixCursor cursor = new MatrixCursor(COLUMNS);
        when(mDownloadManager.query(any())).thenReturn(cursor);
        when(mDownloadManager.getUriForDownloadedFile(DOWNLOAD_ID)).thenReturn(CONTENT_URI);

        DownloadQueryResult result = query();
        assertEquals(DownloadStatus.CANCELLED, result.downloadStatus);
        assertEquals(CONTENT_URI, result.contentUri);
        assertTrue(cursor.isClosed());
    }

    @Test
    public void testQueryDownloadResult_securityExceptionOnContentUri() {
        when(mDownloadManager.query(any()))
                .thenReturn(cursorWithRow(DownloadManager.STATUS_SUCCESSFUL, 0, null));
        when(mDownloadManager.getUriForDownloadedFile(DOWNLOAD_ID))
                .thenThrow(new SecurityException());
        when(mDownloadManager.getMimeTypeForDownloadedFile(DOWNLOAD_ID))
                .thenReturn("application/pdf");

        DownloadQueryResult result = query();
        assertEquals(DownloadStatus.COMPLETE, result.downloadStatus);
        assertNull(result.contentUri);
        assertEquals("application/pdf", result.mimeType);
    }

    @Test
    public void testQueryDownloadResult_queryThrows() {
        when(mDownloadManager.query(any())).thenThrow(new IllegalStateException());

        assertEquals(DownloadStatus.CANCELLED, query().downloadStatus);
    }

    @Test
    public void testEnqueueNewDownload_notifyCompleted() {
        when(mDownloadManager.enqueue(any())).thenReturn(DOWNLOAD_ID);

        DownloadEnqueueResponse response =
                enqueue(newRequest("https://example.com/file.apk", /* notifyCompleted= */ true));
        assertTrue(response.result);
        assertEquals(DOWNLOAD_ID, response.downloadId);
        assertTrue(response.startTime > 0);

        ArgumentCaptor<DownloadManager.Request> captor =
                ArgumentCaptor.forClass(DownloadManager.Request.class);
        verify(mDownloadManager).enqueue(captor.capture());
        ShadowRequest request = Shadows.shadowOf(captor.getValue());
        assertEquals("file.apk", request.getTitle().toString());
        // An empty description falls back to the file name.
        assertEquals("file.apk", request.getDescription().toString());
        assertEquals("application/octet-stream", request.getMimeType().toString());
        assertEquals(
                DownloadManager.Request.VISIBILITY_VISIBLE_NOTIFY_COMPLETED,
                request.getNotificationVisibility());
    }

    @Test
    public void testEnqueueNewDownload_withoutNotification_usesAppDirectory() {
        when(mDownloadManager.enqueue(any())).thenReturn(DOWNLOAD_ID);

        DownloadEnqueueRequest enqueueRequest =
                newRequest("https://example.com/file.apk", /* notifyCompleted= */ false);
        enqueueRequest.description = "description";
        assertTrue(enqueue(enqueueRequest).result);

        ArgumentCaptor<DownloadManager.Request> captor =
                ArgumentCaptor.forClass(DownloadManager.Request.class);
        verify(mDownloadManager).enqueue(captor.capture());
        ShadowRequest request = Shadows.shadowOf(captor.getValue());
        assertEquals("description", request.getDescription().toString());
        assertEquals(
                DownloadManager.Request.VISIBILITY_VISIBLE, request.getNotificationVisibility());
        assertTrue(request.getDestination().getPath().endsWith("/Download/file.apk"));
    }

    @Test
    public void testEnqueueNewDownload_unsupportedScheme() {
        DownloadEnqueueResponse response =
                enqueue(newRequest("ftp://example.com/file.apk", /* notifyCompleted= */ true));
        assertFalse(response.result);
        assertEquals(DownloadUtils.INVALID_SYSTEM_DOWNLOAD_ID, response.downloadId);
        assertEquals(DownloadManager.ERROR_UNHANDLED_HTTP_CODE, response.failureReason);
        verify(mDownloadManager, never()).enqueue(any());
    }

    @Test
    public void testEnqueueNewDownload_enqueueThrowsIllegalArgument() {
        when(mDownloadManager.enqueue(any())).thenThrow(new IllegalArgumentException());

        DownloadEnqueueResponse response =
                enqueue(newRequest("https://example.com/file.apk", /* notifyCompleted= */ true));
        assertFalse(response.result);
        assertEquals(DownloadUtils.INVALID_SYSTEM_DOWNLOAD_ID, response.downloadId);
        assertEquals(DownloadManager.ERROR_UNKNOWN, response.failureReason);
    }

    @Test
    public void testEnqueueNewDownload_enqueueThrowsRuntimeException() {
        when(mDownloadManager.enqueue(any())).thenThrow(new SecurityException());

        DownloadEnqueueResponse response =
                enqueue(newRequest("https://example.com/file.apk", /* notifyCompleted= */ true));
        assertFalse(response.result);
        assertEquals(DownloadUtils.INVALID_SYSTEM_DOWNLOAD_ID, response.downloadId);
        assertEquals(DownloadManager.ERROR_FILE_ERROR, response.failureReason);
    }

    @Test
    public void testAddCompletedDownload_reportsInvalidIdToNative() {
        DownloadManagerBridge.addCompletedDownload(/* callbackId= */ 7L);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mNatives).onAddCompletedDownloadDone(7L, DownloadConstants.INVALID_DOWNLOAD_ID);
    }
}
