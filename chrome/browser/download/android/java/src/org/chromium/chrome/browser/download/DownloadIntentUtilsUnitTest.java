// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.content.Intent;
import android.net.Uri;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;

/** Unit tests for {@link DownloadIntentUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DownloadIntentUtilsUnitTest {
    private static final Uri TEST_CONTENT_URI = Uri.parse("content://media/external/images/1");
    private static final String TEST_ORIGINAL_URL = "https://example.com/test.png";
    private static final String TEST_REFERRER = "https://example.com/page";

    @Test
    @Feature({"Download"})
    public void testCreateViewIntentForUri_WithMimeTypeAndExtras() {
        Intent intent =
                DownloadIntentUtils.createViewIntentForUri(
                        TEST_CONTENT_URI, "IMAGE/PNG", TEST_ORIGINAL_URL, TEST_REFERRER);

        assertEquals(Intent.ACTION_VIEW, intent.getAction());
        assertEquals(TEST_CONTENT_URI, intent.getData());
        assertEquals("image/png", intent.getType());
        assertTrue(
                (intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION)
                        == Intent.FLAG_GRANT_READ_URI_PERMISSION);
        assertTrue(
                (intent.getFlags() & Intent.FLAG_GRANT_WRITE_URI_PERMISSION)
                        == Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        assertTrue(
                (intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK)
                        == Intent.FLAG_ACTIVITY_NEW_TASK);
        assertEquals(
                Uri.parse(TEST_ORIGINAL_URL),
                intent.getParcelableExtra(Intent.EXTRA_ORIGINATING_URI));
        assertEquals(Uri.parse(TEST_REFERRER), intent.getParcelableExtra(Intent.EXTRA_REFERRER));
    }

    @Test
    @Feature({"Download"})
    public void testCreateViewIntentForUri_EmptyMimeTypeAndNullExtras() {
        Intent intent =
                DownloadIntentUtils.createViewIntentForUri(
                        TEST_CONTENT_URI,
                        /* mimeType= */ "",
                        /* originalUrl= */ null,
                        /* referrer= */ null);

        assertEquals(Intent.ACTION_VIEW, intent.getAction());
        assertEquals(TEST_CONTENT_URI, intent.getData());
        assertNull(intent.getType());
        assertFalse(intent.hasExtra(Intent.EXTRA_ORIGINATING_URI));
        assertFalse(intent.hasExtra(Intent.EXTRA_REFERRER));
    }

    @Test
    @Feature({"Download"})
    public void testCreateViewIntentForUri_OriginalUrlOnly() {
        Intent intent =
                DownloadIntentUtils.createViewIntentForUri(
                        TEST_CONTENT_URI,
                        /* mimeType= */ "image/png",
                        TEST_ORIGINAL_URL,
                        /* referrer= */ null);

        assertEquals(
                Uri.parse(TEST_ORIGINAL_URL),
                intent.getParcelableExtra(Intent.EXTRA_ORIGINATING_URI));
        assertFalse(intent.hasExtra(Intent.EXTRA_REFERRER));
    }

    @Test
    @Feature({"Download"})
    public void testCreateViewIntentForUri_ReferrerOnly() {
        Intent intent =
                DownloadIntentUtils.createViewIntentForUri(
                        TEST_CONTENT_URI,
                        /* mimeType= */ "image/png",
                        /* originalUrl= */ null,
                        TEST_REFERRER);

        assertFalse(intent.hasExtra(Intent.EXTRA_ORIGINATING_URI));
        assertEquals(Uri.parse(TEST_REFERRER), intent.getParcelableExtra(Intent.EXTRA_REFERRER));
    }
}
